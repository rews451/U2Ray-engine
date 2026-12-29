// ============================================================================
// Skinning360.cpp — Skeletal Skinning Palette Evaluation & .a360 Loader Stub
// ============================================================================

#include <xtl.h>
#include <string.h>
#include "Engine/Skinning360.h"
#include "Engine/Log360.h"

namespace Skinning360
{
    void EvaluateBonePalette(
        const BoneDef360* bones,
        int boneCount,
        const XMFLOAT4X4* localPoses,
        XMFLOAT4X4* outPalette)
    {
        if (!bones || !localPoses || !outPalette || boneCount <= 0) return;
        if (boneCount > MAX_BONES) boneCount = MAX_BONES;

        XMFLOAT4X4 globalBuf[MAX_BONES];
        for (int i = 0; i < boneCount; ++i)
        {
            XMMATRIX local = XMLoadFloat4x4(&localPoses[i]);
            int p = bones[i].parentIndex;
            XMMATRIX global = (p >= 0 && p < i)
                ? XMMatrixMultiply(local, XMLoadFloat4x4(&globalBuf[p]))
                : local;
            XMStoreFloat4x4(&globalBuf[i], global);

            XMMATRIX invBind = XMLoadFloat4x4(&bones[i].invBindPose);
            XMMATRIX skinM   = XMMatrixMultiply(invBind, global);
            XMStoreFloat4x4(&outPalette[i], skinM);
        }
    }

    bool LoadClipA360(const char* path, SkeletonClip360& outClip)
    {
        ZeroMemory(&outClip, sizeof(outClip));
        if (!path || !path[0]) return false;

        HANDLE hFile = CreateFileA(
            path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            // Safe fallback to NpcAnim360 procedural poses
            return false;
        }

        SkinHeader360 hdr;
        DWORD got = 0;
        BOOL ok = ReadFile(hFile, &hdr, sizeof(hdr), &got, NULL);
        CloseHandle(hFile);

        if (!ok || got != sizeof(hdr) ||
            hdr.magic != A360_MAGIC || hdr.version != A360_VER ||
            hdr.boneCount == 0 || hdr.boneCount > (UINT32)MAX_BONES)
        {
            Log360::Write("[SKIN][WARN] Invalid .a360 header: %s (using NpcAnim360 fallback)", path);
            return false;
        }

        outClip.loaded     = true;
        outClip.boneCount  = (int)hdr.boneCount;
        outClip.frameCount = (int)hdr.frameCount;
        outClip.fps        = hdr.fps;
        Log360::Write("[SKIN] Loaded .a360 skeleton: %s (%d bones, %d frames)",
            path, outClip.boneCount, outClip.frameCount);
        return true;
    }
}
