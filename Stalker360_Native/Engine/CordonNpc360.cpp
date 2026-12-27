// ============================================================================
// CordonNpc360.cpp — Original SoC NPCs (.ogf -> .m360/.t360) in the Rookie Village
// - Loads game:\Data\CordonReal\NPCs\npcs_manifest.txt and all submeshes/textures
//   for novice / wolf / bandit / trader ONCE at Init() (same .m360/.t360 logic
//   as CordonReal360.cpp)
// - Zero heap allocations in game loop (static fixed pools)
// - World matrix per instance: RotationY(yaw) * Translation(x, y, z), drawn via
//   the current CordonShader world/shadow shaders
// - X-button dialogue with smooth face-the-player turning
// ============================================================================

#include <xtl.h>
#include <xgraphics.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "Engine/CordonNpc360.h"
#include "Engine/CordonReal360.h"
#include "Engine/LevelTypes.h"
#include "Engine/Log360.h"
#include "Engine/CordonSectors360.h"   // LineOfSight for spotting / shooting
#include "Engine/Renderer360.h"        // AddFrameStats for the [PERF] profile log

namespace CordonNpc360
{
    static const UINT  MAX_READ_BUF     = 1024u * 1024u; // 1 MB static scratch buffer (Init only)
    static const FLOAT MAIN_MAX_DIST_SQ  = 180.0f * 180.0f;
    static const FLOAT SHADOW_DIST_SQ    = 55.0f * 55.0f;
    static const FLOAT FACE_DIST_SQ      = 6.0f * 6.0f;
    static const FLOAT TALK_DIST_SQ      = 3.5f * 3.5f;
    static const FLOAT LEAVE_DIST_SQ     = 4.5f * 4.5f;
    static const FLOAT TALK_LOOK_DOT     = 0.55f;
    static const FLOAT CHEST_HEIGHT      = 1.20f;

    // Same 32-byte layout as CordonReal360::RealVertex / g_pWorldDecl
    struct NpcVertex
    {
        FLOAT x, y, z;
        FLOAT nx, ny, nz;
        FLOAT u, v;
    };

    struct NpcSubmesh
    {
        bool                    valid;
        IDirect3DVertexBuffer9* vb;
        IDirect3DIndexBuffer9*  ib;
        IDirect3DTexture9*      tex;
        UINT                    vertexCount;
        UINT                    primCount;
    };

    struct NpcModel
    {
        bool       loaded;
        int        submeshCount;
        NpcSubmesh sub[MAX_NPC_SUBMESHES];
    };

    static const char* TYPE_NAMES[MAX_NPC_TYPES] = { "novice", "wolf", "bandit", "trader" };
    // trader_0.m360's detailed face points -Z while novice/wolf/bandit face +Z after export
    static const FLOAT NPC_MODEL_YAW_OFFSET[MAX_NPC_TYPES] = { 0.0f, 0.0f, 0.0f, 3.14159265f };

    static NpcModel     g_Models[MAX_NPC_TYPES];
    static NpcInstance  g_Npcs[MAX_NPC_INSTANCES];
    static int          g_NpcCount        = 0;
    static bool         g_Active          = false;
    static bool         g_InitAttempted   = false;
    static UINT         g_TotalTriangles  = 0;
    static int          g_LoadedSubmeshes = 0;

    static int          g_TalkTarget      = -1;   // NPC the "[X] Поговорить" prompt points to
    static int          g_DialogNpc       = -1;   // >= 0 while the dialogue window is open
    static int          g_DialogNode      = 0;    // current node in the NPC's topic
    static int          g_ClosedTopic     = -1;   // topic of the dialogue closed last frame
    static int          g_DialogSel       = 0;    // highlighted reply
    static FLOAT        g_NavRepeat       = 0.0f; // stick auto-repeat timer
    static int          g_NavStickDir     = 0;    // stick direction being held (debounce)

    static BYTE         g_ReadBuf[MAX_READ_BUF];
    static char         g_ManifestBuf[8192];

    // ------------------------------------------------------------------
    // Static dialogue tables (UTF-8, rendered by the Hud360 5x7 Cyrillic font).
    // Each node: NPC line + up to 4 player replies; reply.nextNode = -1 ends the talk.
    // ------------------------------------------------------------------
    struct DialogNodeDef
    {
        const char* text;
        int         replyCount;
        const char* replies[MAX_DIALOG_REPLIES];
        int         next[MAX_DIALOG_REPLIES];
    };

    static const int TOPIC_WOLF    = 0;
    static const int TOPIC_NOVICE1 = 1;
    static const int TOPIC_NOVICE2 = 2;
    static const int TOPIC_TRADER  = 3;
    static const int TOPIC_TRADER_DONE = 4;   // after the Shustry task has been given
    static const int TOPIC_TRADER_FLASH = 5;  // the player brings the flash drive
    static const int TOPIC_TRADER_COMPLETE = 6;
    static const int TOPIC_WOLF_QUEST = 7;    // first quest briefing
    static const int TOPIC_WOLF_AFTER = 8;
    static const int BUNKER_TRADER_SLOT = 3;
    static const int VILLAGE_WOLF_SLOT = 0;

    static const DialogNodeDef TOPIC_WOLF_DEF[5] =
    {
        { "А, Меченый, живой вернулся. Деревня тебя приняла - это многого стоит, поверь старому сталкеру.",
          4, { "Кто ты такой?", "Что за бандиты на АТП?", "Расскажи про деревню.", "Пока, Волк." },
             { 1, 2, 3, -1 } },
        { "Волк. Держу эту деревню и новичков в ней. Кто хочет жить - слушает, кто умнее всех - в Зоне остается.",
          3, { "Что за бандиты на АТП?", "Расскажи про деревню.", "Ясно. Пока." },
             { 2, 3, -1 } },
        { "На АТП засели бандиты. Обложили мост через насыпь и дань дерут с каждого, кто на север идет.",
          3, { "Как их пробить?", "Расскажи про деревню.", "Понял. Пока." },
             { 4, 3, -1 } },
        { "Тут свои: Сидорович в бункере хабар берет, у костра новички греются. Держись деревни - жить будешь.",
          2, { "Что за бандиты на АТП?", "Пока." },
             { 2, -1 } },
        { "С фланга заходи и на открытый мост не суйся. А сначала к Сидоровичу: без нормального ствола там делать нечего.",
          1, { "Понял. Пока." },
             { -1 } }
    };

    static const DialogNodeDef TOPIC_NOVICE1_DEF[4] =
    {
        { "Я сюда за хабаром пришел, а тут... Шел на шум - а это не шум, а дышит. Понимаешь?",
          4, { "Что за шум?", "Как тут жить?", "Расскажи про аномалии.", "Пока." },
             { 1, 2, 3, -1 } },
        { "Контролер, говорю. Кто в его зону попал, тот сам к нему идет, как на работу. Шум услышишь - беги.",
          2, { "Как тут жить?", "Пока." },
             { 2, -1 } },
        { "Как все: держись деревни, слушай Волка. Хабар из Зоны - Сидоровичу, патроны - тоже ему.",
          2, { "Расскажи про аномалии.", "Пока." },
             { 3, -1 } },
        { "Видел траву, что вертится у моста? \"Жарка\" это. Болт кидай перед собой и не суйся, где воздух плавится.",
          2, { "Как тут жить?", "Спасибо. Пока." },
             { 2, -1 } }
    };

    static const DialogNodeDef TOPIC_NOVICE2_DEF[4] =
    {
        { "Первый раз на Кордоне? Держись деревни и не ходи к насыпи ночью: у военных там приказ стрелять без предупреждения.",
          4, { "Кто такие военные?", "Как аномалию распознать?", "Что тут у костра?", "Пока." },
             { 1, 2, 3, -1 } },
        { "Армия на границе Зоны. Через блокпост не пройдешь, а под мостом у них снайпер. Обходи насыпь стороной.",
          2, { "Как аномалию распознать?", "Понял. Пока." },
             { 2, -1 } },
        { "Старшие говорят: аномалию видно по воздуху и листьям. Пыль закружило - обходи, здесь бегом не проскочишь.",
          2, { "Кто такие военные?", "Спасибо. Пока." },
             { 1, -1 } },
        { "Греемся, байки травим. Я сам недавно тут: накоплю на нормальный ствол и броню - и сразу на север.",
          2, { "Кто такие военные?", "Пока." },
             { 1, -1 } }
    };

    // Canonical first talk with Sidorovich (S.T.A.L.K.E.R.: SoC start): the choice, the
    // experienced-stalker branch about Shustry (the long phrase is paged by "Продолжай."),
    // and the closing line. The novice branch is a short lead-in into the same task.
    static const DialogNodeDef TOPIC_TRADER_DEF[6] =
    {
        { "Значит, выбирай, как мы с тобой поступим: либо я тебе сейчас мозги буду парить, как обычным всем новичкам делаю, либо как с опытным сталкером - получаешь задание, и вперед.",
          2, { "Давай как с новичком. Ничего не помню.", "Давай как с опытным." },
             { 5, 1 } },
        { "Значит, вот что, Меченый. Тут мои ребята возвращались с задания и пропали. Один из них - звать Шустрый - нес мне кой-какую инфу... И пропали совсем рядом, под боком, потому что мост прошел.",
          1, { "Продолжай." },
             { 2 } },
        { "Не знаю, что и думать. Решили кому другому инфу скинуть или сидят водку глушат? Короче: найди Шустрого, живого или мертвого - главное, чтобы флешка при нем была. Принесешь мне.",
          1, { "Продолжай." },
             { 3 } },
        { "Шустрый был из людей Волка - а этот тут, в лагере. Спроси его: наверняка кто-то знает. С оружием и боеприпасами он тебе поможет.",
          1, { "Продолжай." },
             { 4 } },
        { "Да все пока. Принесешь мне флешку, и будем считать, что частично за свое спасение ты расплатился.",
          1, { "Хорошо, я попробую." },
             { -1 } },
        { "Ну, с новичком - так с новичком. Зона, Меченый, - место серьезное: аномалии кругом, мутанты да бандиты каждый шаг стерегут. Без хабара здесь делать нечего, а хабар - это артефакты.",
          2, { "Давай как с опытным.", "Пока." },
             { 1, -1 } }
    };

    // Sidorovich after the task has been given
    static const DialogNodeDef TOPIC_TRADER_DONE_DEF[1] =
    {
        { "Ну что, Меченый, где флешка? Шустрый был из людей Волка - Волк тут, в лагере, спроси его. С оружием и боеприпасами он тебе поможет.",
          1, { "Понял. Пока." },
             { -1 } }
    };

    // Sidorovich takes the flash drive (task closed)
    static const DialogNodeDef TOPIC_TRADER_FLASH_DEF[1] =
    {
        { "Ага, а вот и флешка! Шустрого жалко, но данные дороже. Держи расчет - и это только начало. Поработаешь еще.",
          1, { "Спасибо, Сидорович." },
             { -1 } }
    };

    // Sidorovich after the task
    static const DialogNodeDef TOPIC_TRADER_COMPLETE_DEF[1] =
    {
        { "Хорошая работа, Меченый. Отдыхай, собирай хабар - дело для тебя еще найдется.",
          1, { "Пока, Сидорович." },
             { -1 } }
    };

    // Wolf briefs the bandit camp (active task "Поговорить с Волком")
    static const DialogNodeDef TOPIC_WOLF_QUEST_DEF[4] =
    {
        { "А, Меченый. Сидорович по рации сказал: Шустрый с флешкой пропал у моста, а мост держат бандиты. Лагерь у них к востоку от деревни, за дорогой, на поляне.",
          3, { "Что там за бандиты?", "Есть чем помочь?", "Ясно. Иду." },
             { 1, 2, 3 } },
        { "Их четверо. Вооружены, бьют короткими очередями. Не вылезай на открытое: заходи из-за укрытия и бей по одному.",
          2, { "Есть чем помочь?", "Ясно. Иду." },
             { 2, 3 } },
        { "Держи обойму и аптечку. Сдашь дело - не забудь старика Волка.",
          1, { "Спасибо. Иду." },
             { 3 } },
        { "Флешку ищи у них в лагере - Шустрый ее там обронил. Забери и неси Сидоровичу.",
          1, { "Понял. Пока." },
             { -1 } }
    };

    // Wolf after the briefing
    static const DialogNodeDef TOPIC_WOLF_AFTER_DEF[1] =
    {
        { "Ну что, Меченый? Бандиты к востоку от деревни, за дорогой. Флешку - Сидоровичу, и без глупостей.",
          1, { "Понял. Пока." },
             { -1 } }
    };

    static DialogTopic g_Topics[MAX_DIALOG_TOPICS];

    static void CopyBounded(char* dst, int dstCap, const char* src);

    static void BuildTopic(DialogTopic& dst, const DialogNodeDef* defs, int nodeCount)
    {
        dst.nodeCount = (nodeCount < MAX_DIALOG_NODES) ? nodeCount : MAX_DIALOG_NODES;
        for (int n = 0; n < dst.nodeCount; ++n)
        {
            DialogNode& node = dst.nodes[n];
            ZeroMemory(&node, sizeof(node));
            CopyBounded(node.text, sizeof(node.text), defs[n].text);
            int rc = defs[n].replyCount;
            if (rc < 0) rc = 0;
            if (rc > MAX_DIALOG_REPLIES) rc = MAX_DIALOG_REPLIES;
            node.replyCount = rc;
            for (int r = 0; r < rc; ++r)
            {
                CopyBounded(node.replies[r].text, sizeof(node.replies[r].text), defs[n].replies[r]);
                node.replies[r].nextNode = defs[n].next[r];
            }
        }
    }

    static void BuildTopics()
    {
        BuildTopic(g_Topics[TOPIC_WOLF],    TOPIC_WOLF_DEF,    (int)(sizeof(TOPIC_WOLF_DEF)    / sizeof(TOPIC_WOLF_DEF[0])));
        BuildTopic(g_Topics[TOPIC_NOVICE1], TOPIC_NOVICE1_DEF, (int)(sizeof(TOPIC_NOVICE1_DEF) / sizeof(TOPIC_NOVICE1_DEF[0])));
        BuildTopic(g_Topics[TOPIC_NOVICE2], TOPIC_NOVICE2_DEF, (int)(sizeof(TOPIC_NOVICE2_DEF) / sizeof(TOPIC_NOVICE2_DEF[0])));
        BuildTopic(g_Topics[TOPIC_TRADER],  TOPIC_TRADER_DEF,  (int)(sizeof(TOPIC_TRADER_DEF)  / sizeof(TOPIC_TRADER_DEF[0])));
        BuildTopic(g_Topics[TOPIC_TRADER_DONE], TOPIC_TRADER_DONE_DEF, (int)(sizeof(TOPIC_TRADER_DONE_DEF) / sizeof(TOPIC_TRADER_DONE_DEF[0])));
        BuildTopic(g_Topics[TOPIC_TRADER_FLASH], TOPIC_TRADER_FLASH_DEF, (int)(sizeof(TOPIC_TRADER_FLASH_DEF) / sizeof(TOPIC_TRADER_FLASH_DEF[0])));
        BuildTopic(g_Topics[TOPIC_TRADER_COMPLETE], TOPIC_TRADER_COMPLETE_DEF, (int)(sizeof(TOPIC_TRADER_COMPLETE_DEF) / sizeof(TOPIC_TRADER_COMPLETE_DEF[0])));
        BuildTopic(g_Topics[TOPIC_WOLF_QUEST], TOPIC_WOLF_QUEST_DEF, (int)(sizeof(TOPIC_WOLF_QUEST_DEF) / sizeof(TOPIC_WOLF_QUEST_DEF[0])));
        BuildTopic(g_Topics[TOPIC_WOLF_AFTER], TOPIC_WOLF_AFTER_DEF, (int)(sizeof(TOPIC_WOLF_AFTER_DEF) / sizeof(TOPIC_WOLF_AFTER_DEF[0])));
    }

    static bool IsPow2(UINT v)
    {
        return v > 0u && ((v & (v - 1u)) == 0u);
    }

    static bool IsFiniteBounded(FLOAT val, FLOAT absLimit)
    {
        return (val == val) && (val > -absLimit) && (val < absLimit);
    }

    static DWORD TileFlagsFromTex(IDirect3DTexture9* pTex)
    {
        DWORD flags = 0;
        if (!XGIsPackedTexture(pTex)) flags |= XGTILE_NONPACKED;
        if (XGIsBorderTexture(pTex))  flags |= XGTILE_BORDER;
        return flags;
    }

    static bool ReadWholeFileStatic(const char* path, DWORD& outBytes)
    {
        outBytes = 0;
        HANDLE hFile = CreateFileA(
            path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile == INVALID_HANDLE_VALUE)
        {
            return false;
        }
        DWORD fileSize = GetFileSize(hFile, NULL);
        if (fileSize == INVALID_FILE_SIZE || fileSize == 0 || fileSize > MAX_READ_BUF)
        {
            CloseHandle(hFile);
            return false;
        }
        DWORD bytesRead = 0;
        BOOL ok = ReadFile(hFile, g_ReadBuf, fileSize, &bytesRead, NULL);
        CloseHandle(hFile);
        if (!ok || bytesRead != fileSize)
        {
            return false;
        }
        outBytes = bytesRead;
        return true;
    }

    static IDirect3DTexture9* LoadTextureT360(IDirect3DDevice9* dev, const char* path)
    {
        DWORD sz = 0;
        if (!ReadWholeFileStatic(path, sz) || sz < sizeof(Tex360Header))
        {
            return NULL;
        }
        const Tex360Header* hdr = (const Tex360Header*)g_ReadBuf;
        if (hdr->magic != TEX360_MAGIC || hdr->version != TEX360_VERSION)
        {
            return NULL;
        }
        if (!IsPow2(hdr->width) || !IsPow2(hdr->height) || hdr->width > 512 || hdr->height > 512 ||
            hdr->mipLevels == 0 || hdr->format > 2 || (sizeof(Tex360Header) + hdr->dataSize) > sz)
        {
            return NULL;
        }

        D3DFORMAT d3dFmt = D3DFMT_A8R8G8B8;
        if (hdr->format == 1)      d3dFmt = D3DFMT_DXT1;
        else if (hdr->format == 2) d3dFmt = D3DFMT_DXT5;

        IDirect3DTexture9* pTex = NULL;
        if (FAILED(dev->CreateTexture(hdr->width, hdr->height, hdr->mipLevels, 0, d3dFmt, D3DPOOL_DEFAULT, &pTex, NULL)) || !pTex)
        {
            return NULL;
        }

        DWORD tileFlags = TileFlagsFromTex(pTex);
        DWORD gpuFmt    = XGGetGpuFormat(d3dFmt);
        bool  isTiled   = (XGIsTiledFormat(d3dFmt) != FALSE);

        const BYTE* payload = g_ReadBuf + sizeof(Tex360Header);
        DWORD offset = 0;
        UINT curW = hdr->width;
        UINT curH = hdr->height;

        for (DWORD lvl = 0; lvl < hdr->mipLevels; ++lvl)
        {
            UINT rowPitch = 0;
            UINT lvlBytes = 0;
            if (d3dFmt == D3DFMT_A8R8G8B8)
            {
                rowPitch = curW * 4u;
                lvlBytes = rowPitch * curH;
            }
            else
            {
                UINT bx = (curW + 3u) >> 2;
                UINT by = (curH + 3u) >> 2;
                if (bx == 0) bx = 1;
                if (by == 0) by = 1;
                UINT blockBytes = (d3dFmt == D3DFMT_DXT1) ? 8u : 16u;
                rowPitch = bx * blockBytes;
                lvlBytes = rowPitch * by;
            }
            if (offset + lvlBytes > hdr->dataSize)
            {
                pTex->Release();
                return NULL;
            }

            D3DLOCKED_RECT lr;
            if (FAILED(pTex->LockRect(lvl, &lr, NULL, 0)))
            {
                pTex->Release();
                return NULL;
            }
            const BYTE* srcPtr = payload + offset;
            if (isTiled)
            {
                XGTileTextureLevel(hdr->width, hdr->height, lvl, gpuFmt, tileFlags, lr.pBits, NULL, srcPtr, rowPitch, NULL);
            }
            else
            {
                UINT rows = (d3dFmt == D3DFMT_A8R8G8B8) ? curH : ((curH + 3u) >> 2);
                if (rows == 0) rows = 1;
                BYTE* dstPtr = (BYTE*)lr.pBits;
                for (UINT y = 0; y < rows; ++y)
                {
                    memcpy(dstPtr + y * lr.Pitch, srcPtr + y * rowPitch, rowPitch);
                }
            }
            pTex->UnlockRect(lvl);
            offset += lvlBytes;
            if (curW > 1) curW >>= 1;
            if (curH > 1) curH >>= 1;
        }
        return pTex;
    }

    static bool LoadMeshM360(IDirect3DDevice9* dev, const char* path, NpcSubmesh& outSub)
    {
        DWORD sz = 0;
        if (!ReadWholeFileStatic(path, sz) || sz < sizeof(Mesh360Header))
        {
            return false;
        }

        const Mesh360Header* hdr = (const Mesh360Header*)g_ReadBuf;
        if (hdr->magic != MESH360_MAGIC || hdr->version != MESH360_VERSION)
        {
            return false;
        }
        if (hdr->vertexCount == 0 || hdr->vertexCount > 65535u || hdr->indexCount < 3 || (hdr->indexCount % 3) != 0)
        {
            return false;
        }

        DWORD vbBytes = hdr->vertexCount * (DWORD)sizeof(NpcVertex);
        DWORD ibBytes = hdr->indexCount  * (DWORD)sizeof(WORD);
        if ((DWORD)sizeof(Mesh360Header) + vbBytes + ibBytes > sz)
        {
            return false;
        }

        const NpcVertex* verts = (const NpcVertex*)(g_ReadBuf + sizeof(Mesh360Header));
        const WORD*      inds  = (const WORD*)(g_ReadBuf + sizeof(Mesh360Header) + vbBytes);

        for (UINT i = 0; i < hdr->vertexCount; ++i)
        {
            const NpcVertex& v = verts[i];
            if (!IsFiniteBounded(v.x, 2000.0f) || !IsFiniteBounded(v.y, 2000.0f) || !IsFiniteBounded(v.z, 2000.0f))
            {
                return false;
            }
        }
        for (UINT i = 0; i < hdr->indexCount; ++i)
        {
            if (inds[i] >= hdr->vertexCount)
            {
                return false;
            }
        }

        IDirect3DVertexBuffer9* vb = NULL;
        IDirect3DIndexBuffer9*  ib = NULL;
        if (FAILED(dev->CreateVertexBuffer(vbBytes, 0, 0, D3DPOOL_DEFAULT, &vb, NULL)) || !vb)
        {
            return false;
        }
        if (FAILED(dev->CreateIndexBuffer(ibBytes, 0, D3DFMT_INDEX16, D3DPOOL_DEFAULT, &ib, NULL)) || !ib)
        {
            vb->Release();
            return false;
        }

        VOID* pDst = NULL;
        if (FAILED(vb->Lock(0, 0, &pDst, 0)))
        {
            ib->Release();
            vb->Release();
            return false;
        }
        memcpy(pDst, verts, vbBytes);
        vb->Unlock();

        pDst = NULL;
        if (FAILED(ib->Lock(0, 0, &pDst, 0)))
        {
            ib->Release();
            vb->Release();
            return false;
        }
        memcpy(pDst, inds, ibBytes);
        ib->Unlock();

        outSub.vb          = vb;
        outSub.ib          = ib;
        outSub.vertexCount = hdr->vertexCount;
        outSub.primCount   = hdr->indexCount / 3u;
        return true;
    }

    static void PathToBackslash(char* dst, const char* prefix, const char* rel, int dstCap)
    {
        sprintf_s(dst, dstCap, "%s%s", prefix, rel);
        for (int i = 0; dst[i] != '\0'; ++i)
        {
            if (dst[i] == '/') dst[i] = '\\';
        }
    }

    static int FindTypeByName(const char* name)
    {
        for (int t = 0; t < MAX_NPC_TYPES; ++t)
        {
            if (strcmp(name, TYPE_NAMES[t]) == 0) return t;
        }
        return -1;
    }

    static void CopyBounded(char* dst, int dstCap, const char* src)
    {
        int i = 0;
        for (; src[i] != '\0' && i < dstCap - 1; ++i)
        {
            dst[i] = src[i];
        }
        dst[i] = '\0';
    }

    static void ReleaseSubmesh(NpcSubmesh& s)
    {
        if (s.ib)  { s.ib->Release();  s.ib  = NULL; }
        if (s.vb)  { s.vb->Release();  s.vb  = NULL; }
        if (s.tex) { s.tex->Release(); s.tex = NULL; }
        s.valid = false;
    }

    bool Init(IDirect3DDevice9* dev)
    {
        if (g_InitAttempted)
        {
            return g_Active;
        }
        g_InitAttempted   = true;
        g_Active          = false;
        BuildTopics();
        g_NpcCount        = 0;
        g_TotalTriangles  = 0;
        g_LoadedSubmeshes = 0;
        g_TalkTarget      = -1;
        g_DialogNpc       = -1;
        g_DialogNode      = 0;
        g_DialogSel       = 0;
        ZeroMemory(g_Models, sizeof(g_Models));
        ZeroMemory(g_Npcs, sizeof(g_Npcs));

        if (!dev)
        {
            return false;
        }

        DWORD manSz = 0;
        if (!ReadWholeFileStatic("game:\\Data\\CordonReal\\NPCs\\npcs_manifest.txt", manSz) ||
            manSz == 0 || manSz >= sizeof(g_ManifestBuf))
        {
            Log360::Write("[NPC] npcs_manifest.txt missing - village NPCs disabled");
            return false;
        }
        memcpy(g_ManifestBuf, g_ReadBuf, manSz);
        g_ManifestBuf[manSz] = '\0';

        static char s_MeshRel[192];
        static char s_TexRel[192];
        static char s_NpcId[32];
        static char s_FullPath[320];

        // Pass 1: collect every "npc <id>" line so the pool order follows the manifest
        char* p = g_ManifestBuf;
        while (*p != '\0')
        {
            char* lineEnd = p;
            while (*lineEnd != '\0' && *lineEnd != '\n' && *lineEnd != '\r') ++lineEnd;
            char saved = *lineEnd;
            *lineEnd = '\0';

            if (strncmp(p, "npc ", 4) == 0)
            {
                s_NpcId[0] = '\0';
                if (sscanf_s(p + 4, "%31s", s_NpcId, (unsigned)sizeof(s_NpcId)) == 1)
                {
                    int t = FindTypeByName(s_NpcId);
                    if (t >= 0)
                    {
                        g_Models[t].loaded      = true;
                        g_Models[t].submeshCount = 0;
                        for (int s = 0; s < MAX_NPC_SUBMESHES; ++s) g_Models[t].sub[s].valid = false;
                    }
                }
            }

            if (saved == '\0') break;
            *lineEnd = saved;
            p = lineEnd + 1;
            while (*p == '\n' || *p == '\r') ++p;
        }

        // Pass 2: load every "submesh <npc_id> <idx> <m360_rel> <t360_rel> <verts> <tris>" line
        p = g_ManifestBuf;
        while (*p != '\0')
        {
            char* lineEnd = p;
            while (*lineEnd != '\0' && *lineEnd != '\n' && *lineEnd != '\r') ++lineEnd;
            char saved = *lineEnd;
            *lineEnd = '\0';

            if (strncmp(p, "submesh ", 8) == 0)
            {
                s_NpcId[0]  = '\0';
                s_MeshRel[0] = '\0';
                s_TexRel[0]  = '\0';
                int idx = -1;
                if (sscanf_s(p + 8, "%31s %d %191s %191s",
                        s_NpcId, (unsigned)sizeof(s_NpcId), &idx,
                        s_MeshRel, (unsigned)sizeof(s_MeshRel),
                        s_TexRel, (unsigned)sizeof(s_TexRel)) == 4)
                {
                    int t = FindTypeByName(s_NpcId);
                    if (t >= 0 && g_Models[t].loaded && idx >= 0 && idx < MAX_NPC_SUBMESHES)
                    {
                        NpcSubmesh& sub = g_Models[t].sub[idx];
                        ZeroMemory(&sub, sizeof(sub));

                        PathToBackslash(s_FullPath, "game:\\Data\\CordonReal\\NPCs\\", s_MeshRel, sizeof(s_FullPath));
                        if (LoadMeshM360(dev, s_FullPath, sub))
                        {
                            PathToBackslash(s_FullPath, "game:\\Data\\CordonReal\\NPCs\\", s_TexRel, sizeof(s_FullPath));
                            sub.tex = LoadTextureT360(dev, s_FullPath);
                            sub.valid = true;
                            if (idx + 1 > g_Models[t].submeshCount) g_Models[t].submeshCount = idx + 1;
                            g_TotalTriangles  += sub.primCount;
                            g_LoadedSubmeshes++;
                        }
                        else
                        {
                            Log360::Write("[NPC][WARN] Submesh load failed: %s", s_MeshRel);
                        }
                    }
                }
            }

            if (saved == '\0') break;
            *lineEnd = saved;
            p = lineEnd + 1;
            while (*p == '\n' || *p == '\r') ++p;
        }

        g_Active = (g_LoadedSubmeshes > 0);
        Log360::Write("[NPC] Original SoC NPCs loaded: %d submeshes, %u tris (novice=%d wolf=%d bandit=%d trader=%d)",
            g_LoadedSubmeshes, g_TotalTriangles,
            g_Models[NPC_NOVICE].submeshCount, g_Models[NPC_WOLF].submeshCount,
            g_Models[NPC_BANDIT].submeshCount, g_Models[NPC_TRADER].submeshCount);
        Log360::Flush();
        return g_Active;
    }

    void Shutdown()
    {
        for (int t = 0; t < MAX_NPC_TYPES; ++t)
        {
            for (int s = 0; s < MAX_NPC_SUBMESHES; ++s)
            {
                ReleaseSubmesh(g_Models[t].sub[s]);
            }
            g_Models[t].loaded      = false;
            g_Models[t].submeshCount = 0;
        }
        g_NpcCount        = 0;
        g_TotalTriangles  = 0;
        g_LoadedSubmeshes = 0;
        g_Active          = false;
        g_InitAttempted   = false;
        g_TalkTarget      = -1;
        g_DialogNpc       = -1;
        g_DialogNode      = 0;
        g_DialogSel       = 0;
    }

    bool IsActive()
    {
        return g_Active;
    }

    bool PlaceNpc(int slot, NpcType type, const char* name, FLOAT x, FLOAT y, FLOAT z, FLOAT yaw, int topic)
    {
        if (slot < 0 || slot >= MAX_NPC_INSTANCES || (int)type < 0 || (int)type >= MAX_NPC_TYPES) return false;
        if (topic < 0 || topic >= MAX_DIALOG_TOPICS) return false;

        NpcInstance& n = g_Npcs[slot];
        ZeroMemory(&n, sizeof(n));
        n.type  = type;
        n.x     = x;
        n.y     = y;
        n.z     = z;
        n.yaw   = yaw;
        n.topic = topic;
        CopyBounded(n.name, sizeof(n.name), name ? name : "");
        if (slot + 1 > g_NpcCount) g_NpcCount = slot + 1;

        Log360::Write("[NPC] %s (%s) at (%.2f, %.3f, %.2f) yaw=%.2f", n.name, TYPE_NAMES[type], n.x, n.y, n.z, n.yaw);
        return g_Models[type].loaded;
    }

    static void PlaceVillageNpc(int slot, NpcType type, const char* name, FLOAT x, FLOAT z, int topic)
    {
        // strictly from the heightmap; models face +Z at yaw = 0, start facing the village spawn
        FLOAT y   = CordonReal360::GetTerrainHeight(x, z);
        FLOAT yaw = atan2f(-210.0f - x, -140.0f - z);
        PlaceNpc(slot, type, name, x, y, z, yaw, topic);
    }

    void SpawnVillage()
    {
        g_NpcCount   = 0;
        g_TalkTarget = -1;
        CloseDialog();
        ZeroMemory(g_Npcs, sizeof(g_Npcs));
        if (!g_Active) return;

        PlaceVillageNpc(0, NPC_WOLF,   "Волк",          -206.0f, -136.0f, TOPIC_WOLF);
        PlaceVillageNpc(1, NPC_NOVICE, "Новичок Фанат", -214.0f, -135.0f, TOPIC_NOVICE1);
        PlaceVillageNpc(2, NPC_NOVICE, "Новичок Толик", -202.0f, -143.0f, TOPIC_NOVICE2);
        Log360::Flush();
    }

    bool PlaceBunkerTrader(FLOAT x, FLOAT y, FLOAT z, FLOAT yaw)
    {
        bool ok = PlaceNpc(BUNKER_TRADER_SLOT, NPC_TRADER, "Сидорович", x, y, z, yaw, TOPIC_TRADER);
        Log360::Write("[NPC] Sidorovich loaded=%d (path=%s), pos=(%.2f, %.2f, %.2f), scale=%.2f",
            ok ? 1 : 0,
            "game:\\Data\\CordonReal\\NPCs\\npcs_manifest.txt",
            x, y, z, 1.0f);
        return ok;
    }

    // After the Shustry task: the same spot and pose, the "where is the flash drive?" topic
    bool RetopicBunkerTrader()
    {
        if (BUNKER_TRADER_SLOT >= g_NpcCount) return false;
        const NpcInstance& n = g_Npcs[BUNKER_TRADER_SLOT];
        return PlaceNpc(BUNKER_TRADER_SLOT, n.type, n.name, n.x, n.y, n.z, n.yaw, TOPIC_TRADER_DONE);
    }

    void SetNpcTopic(int slot, int topic)
    {
        if (slot < 0 || slot >= g_NpcCount || topic < 0 || topic >= MAX_DIALOG_TOPICS) return;
        g_Npcs[slot].topic = topic;
        if (g_DialogNpc == slot) CloseDialog();
    }

    // ------------------------------------------------------------------
    // Bandit camp on the clearing east of the village (past the road).
    // Positions were picked from village_heightmap.bin: flat ~-20 m ground, clear of
    // the roof / tree spikes baked into the heightmap.
    // ------------------------------------------------------------------
    enum BanditState
    {
        BSTATE_IDLE   = 0,   // stand, look around
        BSTATE_PATROL,       // stroll inside a small radius around the home point
        BSTATE_ALERT,        // spotted the player: turn + reaction delay
        BSTATE_COMBAT,       // aimed bursts
        BSTATE_DEAD          // falling / lying
    };

    struct BanditAI
    {
        bool     used;
        FLOAT    homeX, homeZ;
        FLOAT    targetX, targetZ;
        int      state;
        FLOAT    hp;
        FLOAT    stateT;      // generic timer of the current state
        FLOAT    fireT;       // time to the next round / next burst
        int      burst;      // rounds left in the current burst
        FLOAT    hitFlash;    // red tint after a player hit
        FLOAT    muzzleT;     // muzzle flash age (seconds, > 0 = visible)
        FLOAT    fall;        // 0 = standing, -pi/2 = lying on the back
    };

    static const FLOAT CAMP_X[BANDIT_COUNT] = { -189.0f, -183.6f, -188.6f, -195.0f };
    static const FLOAT CAMP_Z[BANDIT_COUNT] = { -165.2f, -164.6f, -169.0f, -165.5f };
    static const FLOAT BANDIT_HP          = 100.0f;
    // Aggro radii stay below the distance to the village (Tolik ~27 m, Wolf ~36 m):
    // the camp never reacts to what happens between the houses.
    static const FLOAT BANDIT_SIGHT_DIST  = 22.0f;   // meters, inside the view cone + LOS
    static const FLOAT BANDIT_SENSE_DIST  = 5.0f;    // meters, any direction (steps)
    static const FLOAT BANDIT_HEAR_DIST   = 34.0f;   // meters, a player shot alerts
    static const FLOAT BANDIT_RANGE       = 40.0f;   // meters, rounds stop here
    static const FLOAT BANDIT_FOV_COS     = -0.17f;  // +-100 degrees
    static const FLOAT BANDIT_CALL_DIST   = 25.0f;   // meters, a fighting comrade alerts
    static const FLOAT BANDIT_WALK_SPEED  = 0.75f;
    static const FLOAT BANDIT_WANDER_R    = 2.4f;
    static const FLOAT BANDIT_STEP_RISE   = 0.70f;   // meters: patrol never climbs more
    static const FLOAT BANDIT_ROUND_DMG   = 7.0f;

    static BanditAI g_Bandits[BANDIT_COUNT];
    static FLOAT    g_DamageToPlayer = 0.0f;
    static int      g_BanditShots    = 0;
    static UINT32   g_BanditRng      = 0x24635344u;

    static FLOAT WrapAngle(FLOAT a);   // defined below

    static FLOAT BanditRand()
    {
        g_BanditRng = g_BanditRng * 1664525u + 1013904223u;
        return (FLOAT)((g_BanditRng >> 9) & 0xFFFFu) * (1.0f / 65535.0f);
    }

    static FLOAT ClampB(FLOAT v, FLOAT lo, FLOAT hi)
    {
        return (v < lo) ? lo : ((v > hi) ? hi : v);
    }

    // Fall angle of NPC slot i (bandits only), 0 for everybody else
    static FLOAT NpcFall(int slot)
    {
        int b = slot - BANDIT_FIRST_SLOT;
        if (b < 0 || b >= BANDIT_COUNT || !g_Bandits[b].used) return 0.0f;
        return g_Bandits[b].fall;
    }

    // Body tint of NPC slot i; false = the default material colour
    static bool NpcTint(int slot, XMFLOAT4& outColor)
    {
        int b = slot - BANDIT_FIRST_SLOT;
        if (b < 0 || b >= BANDIT_COUNT || !g_Bandits[b].used) return false;
        const BanditAI& a = g_Bandits[b];
        if (a.hitFlash > 0.0f)
        {
            outColor = XMFLOAT4(1.0f, 0.30f, 0.25f, 0.0f);
            return true;
        }
        if (a.state == BSTATE_DEAD)
        {
            outColor = XMFLOAT4(0.52f, 0.48f, 0.46f, 0.0f);
            return true;
        }
        return false;
    }

    static void BanditShoot(BanditAI& a, FLOAT dist)
    {
        g_BanditShots++;
        a.muzzleT = 0.07f;

        // aimed burst: accuracy drops with distance, a minimum chance always remains
        FLOAT chance = ClampB(0.50f - (dist - 6.0f) * 0.011f, 0.10f, 0.50f);
        if (BanditRand() < chance)
        {
            g_DamageToPlayer += BANDIT_ROUND_DMG;
        }
    }

    void SpawnBandits()
    {
        if (!g_Active) return;
        for (int i = 0; i < BANDIT_COUNT; ++i)
        {
            FLOAT x   = CAMP_X[i];
            FLOAT z   = CAMP_Z[i];
            FLOAT y   = CordonReal360::GetTerrainHeight(x, z);
            FLOAT yaw = atan2f(-210.0f - x, -140.0f - z);   // face the village at first

            bool ok = PlaceNpc(BANDIT_FIRST_SLOT + i, NPC_BANDIT, "Бандит", x, y, z, yaw, TOPIC_WOLF);

            BanditAI& a = g_Bandits[i];
            ZeroMemory(&a, sizeof(a));
            a.used    = ok;
            a.homeX   = x;
            a.homeZ   = z;
            a.targetX = x;
            a.targetZ = z;
            a.state   = BSTATE_IDLE;
            a.hp      = BANDIT_HP;
            a.stateT  = 1.0f + BanditRand() * 3.0f;
        }
        g_DamageToPlayer = 0.0f;
        g_BanditShots    = 0;
        Log360::Write("[NPC] bandit camp: %d bandits, first at (%.1f, %.2f, %.1f)",
            BANDIT_COUNT, CAMP_X[0], CordonReal360::GetTerrainHeight(CAMP_X[0], CAMP_Z[0]), CAMP_Z[0]);
    }

    void UpdateCombat(FLOAT dt, const XMFLOAT3& playerPos, bool playerAlive, bool playerShot, bool playerExposed)
    {
        if (!g_Active) return;

        // a fighting bandit pulls his comrades into the fight
        bool anyFighting = false;
        for (int i = 0; i < BANDIT_COUNT; ++i)
        {
            if (g_Bandits[i].used && g_Bandits[i].state == BSTATE_COMBAT) { anyFighting = true; break; }
        }

        FLOAT turnK = 1.0f - expf(-8.0f * dt);

        for (int i = 0; i < BANDIT_COUNT; ++i)
        {
            BanditAI& a = g_Bandits[i];
            if (!a.used) continue;
            NpcInstance& n = g_Npcs[BANDIT_FIRST_SLOT + i];

            if (a.hitFlash > 0.0f) a.hitFlash = ((a.hitFlash > dt) ? (a.hitFlash - dt) : 0.0f);
            if (a.muzzleT  > 0.0f) a.muzzleT  = ((a.muzzleT  > dt) ? (a.muzzleT  - dt) : 0.0f);

            if (a.state == BSTATE_DEAD)
            {
                // settle on the ground, then stay as a corpse
                if (a.fall > -1.5708f)
                {
                    a.fall -= 4.5f * dt;
                    if (a.fall < -1.5708f) a.fall = -1.5708f;
                }
                continue;
            }

            FLOAT dx   = playerPos.x - n.x;
            FLOAT dz   = playerPos.z - n.z;
            FLOAT dist = sqrtf(dx * dx + dz * dz);
            FLOAT faceYaw = atan2f(dx, dz);

            switch (a.state)
            {
            case BSTATE_IDLE:
            case BSTATE_PATROL:
            {
                // --- spotting: steps close by, the view cone, a player shot, a comrade ---
                FLOAT fwdX = sinf(n.yaw);
                FLOAT fwdZ = cosf(n.yaw);
                FLOAT dot  = (dist > 0.01f) ? ((dx * fwdX + dz * fwdZ) / dist) : 1.0f;
                if (playerAlive && playerExposed &&
                    (dist < BANDIT_SENSE_DIST ||
                     (dist < BANDIT_SIGHT_DIST && dot > BANDIT_FOV_COS) ||
                     (playerShot && dist < BANDIT_HEAR_DIST) ||
                     (anyFighting && dist < BANDIT_CALL_DIST)))
                {
                    // relief / roofs / the bunker shell between the eyes and the target
                    XMFLOAT3 eye(n.x, n.y + 1.55f, n.z);
                    if (dist < BANDIT_SENSE_DIST || CordonSectors360::LineOfSight(eye, playerPos))
                    {
                        a.state  = BSTATE_ALERT;
                        a.stateT = 0.45f + BanditRand() * 0.5f;   // human reaction time
                    }
                    break;
                }

                a.stateT -= dt;
                if (a.state == BSTATE_IDLE)
                {
                    if (a.stateT <= 0.0f)
                    {
                        FLOAT ang = BanditRand() * 6.2831853f;
                        FLOAT r   = BanditRand() * BANDIT_WANDER_R;
                        FLOAT tx  = a.homeX + sinf(ang) * r;
                        FLOAT tz  = a.homeZ + cosf(ang) * r;
                        // the heightmap carries roofs and trees: never aim at a step
                        if (fabsf(CordonReal360::GetTerrainHeight(tx, tz) - n.y) > BANDIT_STEP_RISE)
                        {
                            a.stateT = 1.5f;
                            break;
                        }
                        a.targetX = tx;
                        a.targetZ = tz;
                        a.state   = BSTATE_PATROL;
                        a.stateT  = 8.0f;
                    }
                }
                else
                {
                    FLOAT mx = a.targetX - n.x;
                    FLOAT mz = a.targetZ - n.z;
                    FLOAT md = sqrtf(mx * mx + mz * mz);
                    FLOAT step = BANDIT_WALK_SPEED * dt;
                    if (step > md) step = md;
                    bool homeBound = (fabsf(a.targetX - a.homeX) < 0.01f && fabsf(a.targetZ - a.homeZ) < 0.01f);

                    // ground rising or dropping ahead: turn around towards the home point
                    if (md >= 0.15f && fabsf(CordonReal360::GetTerrainHeight(n.x + (mx / md) * step, n.z + (mz / md) * step) - n.y) > BANDIT_STEP_RISE)
                    {
                        a.targetX = a.homeX;
                        a.targetZ = a.homeZ;
                        a.stateT  = 8.0f;
                        if (homeBound)
                        {
                            a.state  = BSTATE_IDLE;
                            a.stateT = 2.0f + BanditRand() * 4.0f;
                        }
                    }
                    else if (md < 0.15f || a.stateT <= 0.0f)
                    {
                        a.state  = BSTATE_IDLE;
                        a.stateT = 2.0f + BanditRand() * 4.0f;
                    }
                    else
                    {
                        n.x += (mx / md) * step;
                        n.z += (mz / md) * step;
                        n.yaw += WrapAngle(atan2f(mx, mz) - n.yaw) * turnK;
                    }
                }
                break;
            }

            case BSTATE_ALERT:
                n.yaw += WrapAngle(faceYaw - n.yaw) * turnK;
                a.stateT -= dt;
                if (!playerAlive)
                {
                    a.state  = BSTATE_IDLE;
                    a.stateT = 3.0f;
                }
                else if (a.stateT <= 0.0f)
                {
                    a.state = BSTATE_COMBAT;
                    a.fireT = 0.12f;
                    a.burst = 0;
                    a.stateT = 0.0f;
                }
                break;

            case BSTATE_COMBAT:
                n.yaw += WrapAngle(faceYaw - n.yaw) * turnK;
                if (!playerAlive || dist > BANDIT_RANGE)
                {
                    // lost the target: cool down, then go back to the camp
                    a.stateT += dt;
                    if (a.stateT > 4.0f)
                    {
                        a.state  = BSTATE_IDLE;
                        a.stateT = 3.0f;
                    }
                    break;
                }
                a.stateT = 0.0f;
                if (!playerExposed) break;                     // player went into the bunker / stairs
                a.fireT -= dt;
                if (a.fireT <= 0.0f)
                {
                    if (a.burst > 0)
                    {
                        BanditShoot(a, dist);
                        a.burst--;
                        a.fireT = 0.13f;                       // burst cadence
                    }
                    else
                    {
                        // a new burst needs a clear line: no rounds through relief or roofs
                        XMFLOAT3 eye(n.x, n.y + 1.55f, n.z);
                        if (CordonSectors360::LineOfSight(eye, playerPos))
                        {
                            a.burst = 3 + (int)(BanditRand() * 2.0f);
                            a.fireT = 1.0f + BanditRand() * 1.3f;  // pause between bursts
                        }
                        else
                        {
                            a.fireT = 0.35f;                   // look again shortly
                        }
                    }
                }
                break;

            default:
                break;
            }

            n.y = CordonReal360::GetTerrainHeight(n.x, n.z);
        }
    }

    FLOAT TakePlayerDamage()
    {
        FLOAT d = g_DamageToPlayer;
        g_DamageToPlayer = 0.0f;
        return d;
    }

    int TakeBanditShots()
    {
        int s = g_BanditShots;
        g_BanditShots = 0;
        return s;
    }

    int GetMuzzleFlashes(XMFLOAT3* outPos, int maxCount)
    {
        int count = 0;
        for (int i = 0; i < BANDIT_COUNT && count < maxCount; ++i)
        {
            const BanditAI& a = g_Bandits[i];
            if (!a.used || a.muzzleT <= 0.0f) continue;
            const NpcInstance& n = g_Npcs[BANDIT_FIRST_SLOT + i];
            outPos[count++] = XMFLOAT3(n.x + sinf(n.yaw) * 0.45f, n.y + 1.35f, n.z + cosf(n.yaw) * 0.45f);
        }
        return count;
    }

    // Slab test against the standing body box; maxT bounds the search
    static bool RayBodyBox(const XMFLOAT3& o, const XMFLOAT3& d, FLOAT cx, FLOAT loY, FLOAT cz,
                           FLOAT halfXZ, FLOAT height, FLOAT maxT, FLOAT& outT)
    {
        FLOAT tMin = 0.0f;
        FLOAT tMax = maxT;

        const FLOAT lo[3] = { cx - halfXZ, loY,         cz - halfXZ };
        const FLOAT hi[3] = { cx + halfXZ, loY + height, cz + halfXZ };
        const FLOAT op[3] = { o.x, o.y, o.z };
        const FLOAT dp[3] = { d.x, d.y, d.z };
        for (int k = 0; k < 3; ++k)
        {
            if (fabsf(dp[k]) < 1e-6f)
            {
                if (op[k] < lo[k] || op[k] > hi[k]) return false;
                continue;
            }
            FLOAT t1 = (lo[k] - op[k]) / dp[k];
            FLOAT t2 = (hi[k] - op[k]) / dp[k];
            if (t1 > t2) { FLOAT tmp = t1; t1 = t2; t2 = tmp; }
            if (t1 > tMin) tMin = t1;
            if (t2 < tMax) tMax = t2;
            if (tMin > tMax) return false;
        }
        outT = tMin;
        return true;
    }

    int RaycastBandits(const XMFLOAT3& origin, const XMFLOAT3& dir, FLOAT maxDist, FLOAT& outDist)
    {
        int   best   = -1;
        FLOAT bestT  = maxDist;
        for (int i = 0; i < BANDIT_COUNT; ++i)
        {
            const BanditAI& a = g_Bandits[i];
            if (!a.used || a.state == BSTATE_DEAD) continue;
            const NpcInstance& n = g_Npcs[BANDIT_FIRST_SLOT + i];
            if (n.type != NPC_BANDIT) continue;

            FLOAT t;
            if (RayBodyBox(origin, dir, n.x, n.y, n.z, 0.38f, 1.90f, bestT, t) && t < bestT)
            {
                bestT = t;
                best  = BANDIT_FIRST_SLOT + i;
            }
        }
        outDist = bestT;
        return best;
    }

    bool DamageBandit(int index, FLOAT damage, XMFLOAT3& outHitPos)
    {
        int b = index - BANDIT_FIRST_SLOT;
        if (b < 0 || b >= BANDIT_COUNT) return false;
        BanditAI& a = g_Bandits[b];
        if (!a.used || a.state == BSTATE_DEAD) return false;
        const NpcInstance& n = g_Npcs[index];

        a.hitFlash = 0.14f;
        a.hp      -= damage;
        outHitPos  = XMFLOAT3(n.x, n.y + 1.20f, n.z);

        if (a.hp > 0.0f)
        {
            // hit from cover: turn on the shooter at once
            if (a.state != BSTATE_COMBAT)
            {
                a.state  = BSTATE_ALERT;
                a.stateT = 0.25f;
            }
            return false;
        }

        a.hp      = 0.0f;
        a.state   = BSTATE_DEAD;
        a.muzzleT = 0.0f;
        Log360::Write("[NPC] bandit %d down at (%.1f, %.1f)", b, n.x, n.z);
        return true;
    }

    int GetAliveBanditCount()
    {
        int alive = 0;
        for (int i = 0; i < BANDIT_COUNT; ++i)
        {
            if (g_Bandits[i].used && g_Bandits[i].state != BSTATE_DEAD) alive++;
        }
        return alive;
    }

    FLOAT GetNearestBanditDistance(const XMFLOAT3& p)
    {
        FLOAT best = 9999.0f;
        for (int i = 0; i < BANDIT_COUNT; ++i)
        {
            if (!g_Bandits[i].used || g_Bandits[i].state == BSTATE_DEAD) continue;
            const NpcInstance& n = g_Npcs[BANDIT_FIRST_SLOT + i];
            FLOAT dx = n.x - p.x;
            FLOAT dz = n.z - p.z;
            FLOAT d  = sqrtf(dx * dx + dz * dz);
            if (d < best) best = d;
        }
        return best;
    }

    UINT GetAliveMask()
    {
        UINT mask = 0;
        for (int i = 0; i < BANDIT_COUNT; ++i)
        {
            if (g_Bandits[i].used && g_Bandits[i].state != BSTATE_DEAD) mask |= (1u << i);
        }
        return mask;
    }

    void SetAliveMask(UINT mask)
    {
        for (int i = 0; i < BANDIT_COUNT; ++i)
        {
            BanditAI& a = g_Bandits[i];
            if (!a.used) continue;
            if (mask & (1u << i)) continue;
            a.hp      = 0.0f;
            a.state   = BSTATE_DEAD;
            a.muzzleT = 0.0f;
            a.hitFlash = 0.0f;
            a.fall    = -1.5708f;   // already lying
        }
    }


    static FLOAT WrapAngle(FLOAT a)
    {
        while (a >  3.14159265f) a -= 6.2831853f;
        while (a < -3.14159265f) a += 6.2831853f;
        return a;
    }

    void Update(FLOAT dt, const XMFLOAT3& playerPos, FLOAT playerYaw, FLOAT playerPitch)
    {
        if (!g_Active || g_NpcCount <= 0)
        {
            g_TalkTarget = -1;
            g_DialogNpc  = -1;
            return;
        }

        // Smoothly turn toward the player inside 6 m
        FLOAT turnBlend = 1.0f - expf(-7.0f * dt);
        if (turnBlend > 1.0f) turnBlend = 1.0f;
        for (int i = 0; i < g_NpcCount; ++i)
        {
            NpcInstance& n = g_Npcs[i];
            if (n.type == NPC_BANDIT) continue;   // combat AI owns a bandit's facing

            FLOAT dx = playerPos.x - n.x;
            FLOAT dz = playerPos.z - n.z;
            if (dx * dx + dz * dz > FACE_DIST_SQ) continue;

            FLOAT targetYaw = atan2f(dx, dz);
            n.yaw += WrapAngle(targetYaw - n.yaw) * turnBlend;
        }

        // Open dialogue: keep it until the player walks away (> 4.5 m)
        if (g_DialogNpc >= 0)
        {
            if (g_DialogNpc >= g_NpcCount)
            {
                g_DialogNpc = -1;
            }
            else
            {
                const NpcInstance& n = g_Npcs[g_DialogNpc];
                FLOAT dx = playerPos.x - n.x;
                FLOAT dz = playerPos.z - n.z;
                if (dx * dx + dz * dz > LEAVE_DIST_SQ)
                {
                    CloseDialog();
                }
            }
            if (g_DialogNpc >= 0)
            {
                g_TalkTarget = g_DialogNpc;
                return;
            }
        }

        // Talk target: nearest NPC within 3.5 m that the player is looking at
        // (camera forward: +Z at yaw 0, positive pitch looks down)
        FLOAT cp = cosf(playerPitch);
        FLOAT fwdX = cp * sinf(playerYaw);
        FLOAT fwdY = -sinf(playerPitch);
        FLOAT fwdZ = cp * cosf(playerYaw);

        g_TalkTarget = -1;
        FLOAT bestDist = TALK_DIST_SQ;
        for (int i = 0; i < g_NpcCount; ++i)
        {
            const NpcInstance& n = g_Npcs[i];
            if (n.type == NPC_BANDIT) continue;   // no small talk with the bandits
            FLOAT dx = playerPos.x - n.x;
            FLOAT dz = playerPos.z - n.z;
            FLOAT distSq = dx * dx + dz * dz;
            if (distSq >= bestDist) continue;

            FLOAT tx = n.x - playerPos.x;
            FLOAT ty = (n.y + CHEST_HEIGHT) - (playerPos.y);
            FLOAT tz = n.z - playerPos.z;
            FLOAT len = sqrtf(tx * tx + ty * ty + tz * tz);
            if (len < 0.001f) continue;
            FLOAT dot = (tx * fwdX + ty * fwdY + tz * fwdZ) / len;
            if (dot < TALK_LOOK_DOT) continue;

            bestDist    = distSq;
            g_TalkTarget = i;
        }
    }

    int GetTalkTarget()
    {
        return g_TalkTarget;
    }

    bool GetNpcName(int index, const char*& outName)
    {
        if (index < 0 || index >= g_NpcCount)
        {
            outName = "";
            return false;
        }
        outName = g_Npcs[index].name;
        return true;
    }

    bool IsDialogOpen()
    {
        return g_DialogNpc >= 0;
    }

    // Topic of the open dialogue (-1 when closed): lets the story track its progress
    int GetDialogTopic()
    {
        if (g_DialogNpc < 0 || g_DialogNpc >= g_NpcCount) return -1;
        return g_Npcs[g_DialogNpc].topic;
    }

    int GetDialogNodeIndex()
    {
        return (g_DialogNpc >= 0) ? g_DialogNode : -1;
    }

    int TakeClosedDialogTopic()
    {
        int t = g_ClosedTopic;
        g_ClosedTopic = -1;
        return t;
    }

    void CloseDialog()
    {
        if (g_DialogNpc >= 0 && g_DialogNpc < g_NpcCount)
        {
            g_ClosedTopic = g_Npcs[g_DialogNpc].topic;
        }
        g_DialogNpc   = -1;
        g_DialogNode  = 0;
        g_DialogSel   = 0;
        g_NavRepeat   = 0.0f;
        g_NavStickDir = 0;
    }

    void UpdateDialogInput(FLOAT dt, bool dpadUp, bool dpadDown, FLOAT stickY)
    {
        if (g_DialogNpc < 0 || g_DialogNpc >= g_NpcCount) return;

        const DialogTopic& topic = g_Topics[g_Npcs[g_DialogNpc].topic];
        if (g_DialogNode < 0 || g_DialogNode >= topic.nodeCount) return;
        int replyCount = topic.nodes[g_DialogNode].replyCount;
        if (replyCount <= 1)
        {
            g_DialogSel = 0;
            return;
        }

        int dir = 0;
        if (dpadUp)   dir = -1;
        if (dpadDown) dir = +1;

        // Left stick with debounce: immediate step on push, then auto-repeat while held
        int stickDir = 0;
        if (stickY < -0.60f) stickDir = -1;
        if (stickY >  0.60f) stickDir = +1;
        if (stickDir != g_NavStickDir)
        {
            g_NavStickDir = stickDir;
            g_NavRepeat   = 0.40f;
            if (dir == 0 && stickDir != 0) dir = stickDir;
        }
        else if (stickDir != 0)
        {
            g_NavRepeat -= dt;
            if (g_NavRepeat <= 0.0f)
            {
                g_NavRepeat = 0.18f;
                if (dir == 0) dir = stickDir;
            }
        }

        if (dir != 0)
        {
            g_DialogSel = (g_DialogSel + dir + replyCount) % replyCount;
        }
    }

    static void OpenDialog(int npcIndex)
    {
        g_DialogNpc   = npcIndex;
        g_DialogNode  = 0;
        g_DialogSel   = 0;
        g_NavRepeat   = 0.0f;
        g_NavStickDir = 0;
    }

    bool HandleInteract(bool xPressed, bool aPressed, bool bPressed)
    {
        if (!g_Active) return false;

        if (g_DialogNpc >= 0)
        {
            if (g_DialogNpc >= g_NpcCount)
            {
                CloseDialog();
                return false;
            }
            if (bPressed)
            {
                CloseDialog();
                return true;
            }
            if (xPressed || aPressed)
            {
                // Select the highlighted reply: follow its link or end the talk
                const DialogTopic& topic = g_Topics[g_Npcs[g_DialogNpc].topic];
                if (g_DialogNode < 0 || g_DialogNode >= topic.nodeCount)
                {
                    CloseDialog();
                    return true;
                }
                const DialogNode& node = topic.nodes[g_DialogNode];
                int sel = (node.replyCount > 0) ? (g_DialogSel % node.replyCount) : 0;
                int next = (node.replyCount > 0) ? node.replies[sel].nextNode : -1;
                if (next < 0 || next >= topic.nodeCount)
                {
                    CloseDialog();
                }
                else
                {
                    g_DialogNode  = next;
                    g_DialogSel   = 0;
                    g_NavRepeat   = 0.0f;
                    g_NavStickDir = 0;
                }
                return true;
            }
            return false;
        }

        if (xPressed && g_TalkTarget >= 0 && g_TalkTarget < g_NpcCount)
        {
            OpenDialog(g_TalkTarget);
            return true;
        }
        return false;
    }

    static bool GetCurrentDialogNode(const char*& outName, const DialogNode*& outNode)
    {
        outName = "";
        outNode = NULL;
        if (g_DialogNpc < 0 || g_DialogNpc >= g_NpcCount) return false;

        const NpcInstance& n = g_Npcs[g_DialogNpc];
        if (n.topic < 0 || n.topic >= MAX_DIALOG_TOPICS) return false;
        const DialogTopic& topic = g_Topics[n.topic];
        if (g_DialogNode < 0 || g_DialogNode >= topic.nodeCount) return false;

        outName = n.name;
        outNode = &topic.nodes[g_DialogNode];
        return true;
    }

    bool GetDialog(const char*& outName, const char*& outLine, int& outIndex, int& outCount)
    {
        const DialogNode* node = NULL;
        outLine  = "";
        outIndex = 0;
        outCount = 0;
        if (!GetCurrentDialogNode(outName, node)) return false;

        outLine  = node->text;
        outIndex = g_DialogSel + 1;
        outCount = node->replyCount;
        return true;
    }

    bool GetDialogInfo(const char*& outName, const char*& outText, int& outSel, int& outReplyCount)
    {
        const DialogNode* node = NULL;
        outText       = "";
        outSel        = 0;
        outReplyCount = 0;
        if (!GetCurrentDialogNode(outName, node)) return false;

        outText       = node->text;
        outReplyCount = node->replyCount;
        outSel        = (node->replyCount > 0) ? (g_DialogSel % node->replyCount) : 0;
        return true;
    }

    const char* GetDialogReply(int index)
    {
        const char* name = "";
        const DialogNode* node = NULL;
        if (!GetCurrentDialogNode(name, node)) return "";
        if (index < 0 || index >= node->replyCount) return "";
        return node->replies[index].text;
    }

    int GetLoadedSubmeshCount()
    {
        return g_LoadedSubmeshes;
    }

    UINT GetTotalTriangles()
    {
        return g_TotalTriangles;
    }

    static XMMATRIX BuildWorld(const NpcInstance& n, int slot)
    {
        // a downed bandit tips over backwards (head towards -Z of his own facing)
        FLOAT yawOff = ((int)n.type >= 0 && (int)n.type < MAX_NPC_TYPES) ? NPC_MODEL_YAW_OFFSET[n.type] : 0.0f;
        return XMMatrixRotationY(n.yaw + yawOff) * XMMatrixRotationX(NpcFall(slot)) *
               XMMatrixTranslation(n.x, n.y, n.z);
    }

    void RenderShadow(IDirect3DDevice9* dev, const XMMATRIX& lightViewProj, const XMFLOAT3& camPos)
    {
        if (!g_Active || !dev) return;

        for (int i = 0; i < g_NpcCount; ++i)
        {
            const NpcInstance& n = g_Npcs[i];
            const NpcModel& m = g_Models[n.type];
            if (!m.loaded) continue;

            FLOAT dx = n.x - camPos.x;
            FLOAT dz = n.z - camPos.z;
            if (dx * dx + dz * dz > SHADOW_DIST_SQ) continue;

            XMMATRIX world = BuildWorld(n, i);
            XMMATRIX wlvT  = XMMatrixTranspose(XMMatrixMultiply(world, lightViewProj));
            dev->SetVertexShaderConstantF(4, (const FLOAT*)&wlvT, 4);

            for (int s = 0; s < m.submeshCount; ++s)
            {
                const NpcSubmesh& sub = m.sub[s];
                if (!sub.valid) continue;

                dev->SetIndices(NULL);
                dev->SetStreamSource(0, sub.vb, 0, sizeof(NpcVertex));
                dev->SetIndices(sub.ib);
                dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, sub.vertexCount, 0, sub.primCount);
                Renderer360::AddFrameStats(1, sub.primCount);
            }
        }
    }

    void RenderMain(
        IDirect3DDevice9* dev,
        const XMMATRIX& viewProj,
        const XMMATRIX& lightViewProj,
        const XMFLOAT3& camPos,
        IDirect3DTexture9* fallbackTex)
    {
        if (!g_Active || !dev) return;

        XMMATRIX lvpT = XMMatrixTranspose(lightViewProj);
        XMFLOAT4 uvOne(1.0f, 1.0f, 0.0f, 0.0f);
        XMFLOAT4 objCol(0.96f, 0.96f, 0.96f, 0.0f);
        XMFLOAT4 flashZero(0.0f, 0.0f, 0.0f, 0.0f);

        dev->SetVertexShaderConstantF(8,  (const FLOAT*)&lvpT,     4);
        dev->SetVertexShaderConstantF(12, (const FLOAT*)&uvOne,    1);
        dev->SetPixelShaderConstantF(0,   (const FLOAT*)&objCol,   1);
        dev->SetPixelShaderConstantF(11,  (const FLOAT*)&flashZero, 1);

        for (int i = 0; i < g_NpcCount; ++i)
        {
            const NpcInstance& n = g_Npcs[i];
            const NpcModel& m = g_Models[n.type];
            if (!m.loaded) continue;

            FLOAT dx = n.x - camPos.x;
            FLOAT dy = (n.y + 0.9f) - camPos.y;
            FLOAT dz = n.z - camPos.z;
            if (dx * dx + dy * dy + dz * dz > MAIN_MAX_DIST_SQ) continue;

            // hit flash (red) / corpse (darker) tint and the muzzle flash boost
            XMFLOAT4 tint = objCol;
            XMFLOAT4 flash = flashZero;
            int b = i - BANDIT_FIRST_SLOT;
            if (b >= 0 && b < BANDIT_COUNT && g_Bandits[b].used)
            {
                NpcTint(i, tint);
                if (g_Bandits[b].muzzleT > 0.0f) flash = XMFLOAT4(0.90f, 0.60f, 0.25f, 0.0f);
            }
            dev->SetPixelShaderConstantF(0,  (const FLOAT*)&tint,  1);
            dev->SetPixelShaderConstantF(11, (const FLOAT*)&flash, 1);

            XMMATRIX world = BuildWorld(n, i);
            XMMATRIX wT    = XMMatrixTranspose(world);
            XMMATRIX wvpT  = XMMatrixTranspose(XMMatrixMultiply(world, viewProj));
            dev->SetVertexShaderConstantF(0, (const FLOAT*)&wT,   4);
            dev->SetVertexShaderConstantF(4, (const FLOAT*)&wvpT, 4);

            for (int s = 0; s < m.submeshCount; ++s)
            {
                const NpcSubmesh& sub = m.sub[s];
                if (!sub.valid) continue;

                IDirect3DTexture9* tex = sub.tex ? sub.tex : fallbackTex;
                if (tex) dev->SetTexture(0, tex);

                dev->SetIndices(NULL);
                dev->SetStreamSource(0, sub.vb, 0, sizeof(NpcVertex));
                dev->SetIndices(sub.ib);
                dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, sub.vertexCount, 0, sub.primCount);
                Renderer360::AddFrameStats(1, sub.primCount);
            }
        }
    }
}
