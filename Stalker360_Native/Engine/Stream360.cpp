// ============================================================================
// Stream360.cpp — Native Xbox 360 Zero-Alloc TCP LAN Video Preview (~30 FPS)
// - Retail/Freeboot XNet requires setsockopt 0x5802 + 0x5801 ("insecure" mode)
// - Captures finished 1280x720 D3DFMT_LE_X8R8G8B8 front buffer before Present
// - Subsamples 4:1 to 320x180 via precomputed XGAddress2DTiledOffset lookup table
// - Converts to Little-Endian RGB565 and streams non-blocking over TCP:7777
// - Zero capture/network work when no PC viewer is connected
// ============================================================================

#include <xtl.h>
#include <winsockx.h>
#include <xgraphics.h>
#include <string.h>

#include "Stream360.h"
#include "Log360.h"

namespace Stream360
{
    static const int    STREAM_W    = 320;
    static const int    STREAM_H    = 180;
    static const USHORT STREAM_PORT = 7777;
    static const int    FRAME_BYTES = 8 + STREAM_W * STREAM_H * 2; // 115,208 bytes

    // Precomputed tiled byte offsets into 1280x720 D3DFMT_LE_X8R8G8B8 front buffer (~230 KB)
    static UINT g_TileByteOffsets[STREAM_H][STREAM_W];
    static BYTE g_FrameBuf[FRAME_BYTES];

    static SOCKET        g_ListenSock   = INVALID_SOCKET;
    static SOCKET        g_ClientSock   = INVALID_SOCKET;
    static bool          g_XNetStarted  = false;
    static bool          g_WsaStarted   = false;
    static bool          g_NetReady     = false;
    static LARGE_INTEGER g_QpcFreq;
    static LARGE_INTEGER g_LastCapTick;
    static int           g_SendOffset   = 0;
    static int           g_SendTotal    = 0;

    static void ApplyInsecureSocketOpts(SOCKET s, bool logResult)
    {
        BOOL bTrue = TRUE;
        int r1 = setsockopt(s, SOL_SOCKET, 0x5802, (const char*)&bTrue, sizeof(BOOL));
        int r2 = setsockopt(s, SOL_SOCKET, 0x5801, (const char*)&bTrue, sizeof(BOOL));
        u_long nonBlock = 1;
        int r3 = ioctlsocket(s, FIONBIO, &nonBlock);
        if (logResult)
        {
            Log360::Write("[STREAM] setsockopt(0x5802)=%d (err=%d), setsockopt(0x5801)=%d (err=%d), FIONBIO=%d",
                r1, (r1 == 0) ? 0 : WSAGetLastError(),
                r2, (r2 == 0) ? 0 : WSAGetLastError(),
                r3);
        }
    }

    static void CloseClient()
    {
        if (g_ClientSock != INVALID_SOCKET)
        {
            closesocket(g_ClientSock);
            g_ClientSock = INVALID_SOCKET;
        }
        g_SendOffset = 0;
        g_SendTotal  = 0;
    }

    static void PumpSend()
    {
        for (int iter = 0; iter < 32; ++iter)
        {
            if (g_ClientSock == INVALID_SOCKET || g_SendOffset >= g_SendTotal)
            {
                break;
            }
            int remaining = g_SendTotal - g_SendOffset;
            int sent = send(g_ClientSock, (const char*)(g_FrameBuf + g_SendOffset), remaining, 0);
            if (sent > 0)
            {
                g_SendOffset += sent;
            }
            else if (sent == SOCKET_ERROR)
            {
                int err = WSAGetLastError();
                if (err == WSAEWOULDBLOCK)
                {
                    break;
                }
                Log360::Write("[STREAM] PC preview client disconnected (send err=%d)", err);
                CloseClient();
                break;
            }
            else
            {
                Log360::Write("[STREAM] PC preview client closed connection");
                CloseClient();
                break;
            }
        }
    }

    bool Init()
    {
        if (g_NetReady)
        {
            return true;
        }

        // Precompute Xenos 2D tiled byte offsets for 4x4 downsampling of 1280x720 (4 Bpp)
        for (int y = 0; y < STREAM_H; ++y)
        {
            UINT srcY = (UINT)(y * 4);
            for (int x = 0; x < STREAM_W; ++x)
            {
                UINT srcX = (UINT)(x * 4);
                g_TileByteOffsets[y][x] = XGAddress2DTiledOffset(srcX, srcY, 1280, 4) * 4;
            }
        }
        QueryPerformanceFrequency(&g_QpcFreq);
        g_LastCapTick.QuadPart = 0;

        XNetStartupParams xnsp;
        ZeroMemory(&xnsp, sizeof(xnsp));
        xnsp.cfgSizeOfStruct = sizeof(XNetStartupParams);
        xnsp.cfgFlags = XNET_STARTUP_BYPASS_SECURITY;
        INT xnetErr = XNetStartup(&xnsp);
        if (xnetErr != 0)
        {
            Log360::Write("[STREAM] XNetStartup failed: %d", xnetErr);
            return false;
        }
        g_XNetStarted = true;

        WSADATA wsaData;
        INT wsaErr = WSAStartup(MAKEWORD(2, 2), &wsaData);
        if (wsaErr != 0)
        {
            Log360::Write("[STREAM] WSAStartup failed: %d", wsaErr);
            Shutdown();
            return false;
        }
        g_WsaStarted = true;

        g_ListenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (g_ListenSock == INVALID_SOCKET)
        {
            Log360::Write("[STREAM] socket() failed: %d", WSAGetLastError());
            Shutdown();
            return false;
        }

        ApplyInsecureSocketOpts(g_ListenSock, true);

        BOOL reuse = TRUE;
        setsockopt(g_ListenSock, SOL_SOCKET, SO_REUSEADDR, (const char*)&reuse, sizeof(reuse));

        sockaddr_in bindAddr;
        ZeroMemory(&bindAddr, sizeof(bindAddr));
        bindAddr.sin_family      = AF_INET;
        bindAddr.sin_addr.s_addr = INADDR_ANY;
        bindAddr.sin_port        = htons(STREAM_PORT);

        if (bind(g_ListenSock, (const sockaddr*)&bindAddr, sizeof(bindAddr)) == SOCKET_ERROR)
        {
            Log360::Write("[STREAM] bind(%u) failed: %d", (unsigned)STREAM_PORT, WSAGetLastError());
            Shutdown();
            return false;
        }

        if (listen(g_ListenSock, 1) == SOCKET_ERROR)
        {
            Log360::Write("[STREAM] listen(%u) failed: %d", (unsigned)STREAM_PORT, WSAGetLastError());
            Shutdown();
            return false;
        }

        g_ClientSock           = INVALID_SOCKET;
        g_LastCapTick.QuadPart = 0;
        g_SendOffset           = 0;
        g_SendTotal            = 0;
        g_NetReady             = true;

        Log360::Write("[STREAM] TCP live preview server listening on port %u (%dx%d RGB565, 30 FPS)",
            (unsigned)STREAM_PORT, STREAM_W, STREAM_H);
        return true;
    }

    void TickAndCapture(IDirect3DDevice9* pDevice)
    {
        if (!g_NetReady || g_ListenSock == INVALID_SOCKET || pDevice == NULL)
        {
            return;
        }

        // 1. Accept incoming PC viewer if none connected yet. The accept() syscall is
        // cheap but not free: poll for a client only every 30 frames (~0.5 s), so a
        // session without a PC previewer costs effectively zero per-frame time.
        if (g_ClientSock == INVALID_SOCKET)
        {
            static int s_AcceptSkip = 0;
            if (s_AcceptSkip > 0)
            {
                s_AcceptSkip--;
                return;
            }
            s_AcceptSkip = 30;

            SOCKET client = accept(g_ListenSock, NULL, NULL);
            if (client != INVALID_SOCKET)
            {
                g_ClientSock = client;
                ApplyInsecureSocketOpts(g_ClientSock, true);
                int sndBuf = 524288;
                setsockopt(g_ClientSock, SOL_SOCKET, SO_SNDBUF, (const char*)&sndBuf, sizeof(sndBuf));
                BOOL noDelay = TRUE;
                setsockopt(g_ClientSock, IPPROTO_TCP, TCP_NODELAY, (const char*)&noDelay, sizeof(noDelay));
                g_SendOffset           = 0;
                g_SendTotal            = 0;
                g_LastCapTick.QuadPart = 0;
                Log360::Write("[STREAM] PC preview client connected");
            }
        }

        if (g_ClientSock == INVALID_SOCKET)
        {
            return;
        }

        // 2. Finish sending any pending frame buffer without blocking 60 Hz loop
        PumpSend();
        if (g_ClientSock == INVALID_SOCKET || g_SendOffset < g_SendTotal)
        {
            return;
        }

        // 3. QPC-based 30 FPS pacing (avoids wasting an idle frame after PumpSend finishes)
        LARGE_INTEGER nowTick;
        QueryPerformanceCounter(&nowTick);
        if (g_LastCapTick.QuadPart != 0 && g_QpcFreq.QuadPart > 0)
        {
            DOUBLE dtSec = (DOUBLE)(nowTick.QuadPart - g_LastCapTick.QuadPart) / (DOUBLE)g_QpcFreq.QuadPart;
            if (dtSec < 0.032)
            {
                return;
            }
        }
        g_LastCapTick = nowTick;

        D3DTexture* pFront = NULL;
        if (FAILED(pDevice->GetFrontBuffer(&pFront)) || pFront == NULL)
        {
            return;
        }

        D3DLOCKED_RECT lr;
        if (SUCCEEDED(pFront->LockRect(0, &lr, NULL, D3DLOCK_READONLY)))
        {
            const BYTE* base = (const BYTE*)lr.pBits;

            g_FrameBuf[0] = 'S';
            g_FrameBuf[1] = 'X';
            g_FrameBuf[2] = '3';
            g_FrameBuf[3] = '6';
            g_FrameBuf[4] = (BYTE)((STREAM_W >> 8) & 0xFF);
            g_FrameBuf[5] = (BYTE)(STREAM_W & 0xFF);
            g_FrameBuf[6] = (BYTE)((STREAM_H >> 8) & 0xFF);
            g_FrameBuf[7] = (BYTE)(STREAM_H & 0xFF);

            BYTE* dst = g_FrameBuf + 8;
            for (int y = 0; y < STREAM_H; ++y)
            {
                const UINT* rowOffsets = g_TileByteOffsets[y];
                for (int x = 0; x < STREAM_W; ++x)
                {
                    const BYTE* p = base + rowOffsets[x];
                    // D3DFMT_LE_X8R8G8B8 byte layout: p[0]=B, p[1]=G, p[2]=R
                    USHORT rgb565 = (USHORT)((((UINT)p[2] >> 3) << 11) |
                                             (((UINT)p[1] >> 2) << 5)  |
                                              ((UINT)p[0] >> 3));
                    // Little-Endian RGB565 for Pillow "BGR;16" decoder
                    dst[0] = (BYTE)(rgb565 & 0xFF);
                    dst[1] = (BYTE)((rgb565 >> 8) & 0xFF);
                    dst += 2;
                }
            }

            pFront->UnlockRect(0);

            g_SendOffset = 0;
            g_SendTotal  = FRAME_BYTES;
            PumpSend();
        }
        // NOTE: Do NOT call pFront->Release() — GetFrontBuffer does not AddRef on Xbox 360.
    }

    void Shutdown()
    {
        CloseClient();
        g_NetReady = false;

        if (g_ListenSock != INVALID_SOCKET)
        {
            closesocket(g_ListenSock);
            g_ListenSock = INVALID_SOCKET;
        }
        if (g_WsaStarted)
        {
            WSACleanup();
            g_WsaStarted = false;
        }
        if (g_XNetStarted)
        {
            XNetCleanup();
            g_XNetStarted = false;
        }
    }
}
