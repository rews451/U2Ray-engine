// ============================================================================
// StalkerGame360.cpp — IGame360 Adapter Wrapping Cordon / Combat / Quest Systems
// ============================================================================

#include <xtl.h>
#include "Game/StalkerGame360.h"
#include "Game/CordonScene.h"
#include "Engine/Combat360.h"
#include "Engine/QuestFlow360.h"
#include "Engine/Cutscene360.h"
#include "Engine/Dialogue360.h"
#include "Engine/NpcAnim360.h"
#include "Engine/Viewmodel360.h"
#include "Engine/LevelManager360.h"
#include "Engine/Entity360.h"
#include "Engine/Physics360.h"
#include "Engine/Script360.h"
#include "Engine/DebugDraw360.h"
#include "Engine/Log360.h"

static StalkerGame360 g_StalkerGameInstance;

IGame360* StalkerGame360::GetInstance()
{
    return &g_StalkerGameInstance;
}

bool StalkerGame360::OnInit()
{
    NpcAnim360::Reset();
    Dialogue360::LoadFromFile("game:\\Data\\dialogues.txt");
    Viewmodel360::Init();
    Entity360::Init();
    Physics360::Init();
    Combat360::Init();
    QuestFlow360::Reset();
    Script360::Load("game:\\Data\\scripts.txt");
    DebugDraw360::Init();
    Log360::Write("[GAME] Initialized adapter: %s", GetName());
    return true;
}

void StalkerGame360::OnUpdate(float dt)
{
    // Core scene/combat updates are coordinated with Main.cpp state transitions.
    (void)dt;
}

void StalkerGame360::OnRender3D()
{
    // Driven by CordonScene::Render during STATE_PLAYING.
}

void StalkerGame360::OnRenderHUD()
{
    // Driven by Hud360::Render during STATE_PLAYING.
}

void StalkerGame360::OnShutdown()
{
    Viewmodel360::Shutdown();
    Dialogue360::Close();
    if (Cutscene360::IsActive())
    {
        Cutscene360::SkipIntro();
    }
    Log360::Write("[GAME] Shutdown adapter: %s", GetName());
}

const char* StalkerGame360::GetName() const
{
    return "XenRay (Cordon)";
}
