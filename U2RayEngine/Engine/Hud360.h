#pragma once
#include <xtl.h>
#include <xboxmath.h>

#define MAX_HUD_ENEMY_PIPS   32
#define MAX_HUD_ANOMALY_PIPS 24

namespace Hud360
{
    struct HudState
    {
        FLOAT    health;
        FLOAT    maxHealth;
        FLOAT    stamina;
        FLOAT    maxStamina;
        int      weaponId;
        int      ammoInMag;
        int      magSize;
        int      ammoReserve;
        int      medkitCount;
        int      medkitMax;
        int      rubles;
        FLOAT    healFlashAlpha;
        bool     hasMedusa;
        bool     hasVyvert;
        bool     tradeMenuOpen;
        int      tradeSelected;
        bool     tradeStatusError;
        char     tradeStatus[128];
        int      weatherMode;
        FLOAT    weatherBannerTimer;
        bool     isReloading;
        bool     flashlightOn;
        bool     isDead;
        bool     isPaused;
        bool     showDebug;
        bool     dataFromFile;
        bool     ramWithinBudget;
        DWORD    ramUsedMB;
        DWORD    ramAvailMB;
        FLOAT    adsBlend;
        FLOAT    sprintBlend;
        FLOAT    kickBackZ;
        FLOAT    spreadHeat;                // dynamic crosshair spread (shots + running)
        FLOAT    hitMarkerTimer;
        bool     hitMarkerHeadshot;
        FLOAT    damageFlashAlpha;
        FLOAT    fps;
        FLOAT    frameMs;
        FLOAT    updateMs;
        FLOAT    renderMs;
        int      aliveEnemies;
        int      totalEnemies;
        int      loadedMeshes;
        int      loadedCustomTex;
        bool     enemyAlivePips[MAX_HUD_ENEMY_PIPS];
        XMFLOAT3 playerPos;

        // Optional mission/prompt/dialog HUD state
        bool     questActive;
        bool     showCredits;
        FLOAT    creditsScrollY;
        char     questTitle[128];
        char     questDistText[96];
        bool     showPrompt;
        char     promptText[96];
        bool     showDialog;
        char     dialogLine1[128];
        char     dialogLine2[128];

        // Optional generic dialog state
        bool     npcDialogOpen;
        char     npcDialogName[40];
        char     npcDialogLine[512];
        int      npcDialogIndex;
        int      npcDialogCount;
        // Reply menu (up to 4 player replies; 0 = plain line mode, e.g. the intro monologue)
        int      npcReplyCount;
        int      npcReplySel;
        char     npcReplyText[4][96];
        char     npcDialogHint[80];

        // Intro cutscene letterbox + sector location banner
        bool     cutscene;
        char     locationName[48];
        FLOAT    locationTimer;

        // Story task banner ("Новое задание: ...") + binocular mask (0..1) in safe zones
        char     taskName[96];
        FLOAT    taskTimer;
        FLOAT    binocular;

        // Optional pause menu state
        bool     pauseMenu;
        int      pauseSel;                 // 0 = continue .. 4 = exit
        int      pauseSlot;                // 1..3, highlighted save / load slot
        int      pauseSlotState[3];        // SaveSystem360::SlotState
        char     pauseSlotText[3][64];
        char     pauseNote[48];
        FLOAT    pauseNoteTimer;
        char     buildTime[32];
        FLOAT    deathFade;                  // 0..1 fade-in of the death screen

        // GTA5 lock-on, anomaly detector & circular PDA mini-radar
        bool     lockActive;
        FLOAT    anomalyDanger;
        int      anomalyType;
        FLOAT    playerYaw;
        bool     hasMarkerPos;
        XMFLOAT3 markerPos;
        bool     hasTraderPos;
        XMFLOAT3 traderPos;
        bool     hasExitPos;
        XMFLOAT3 exitPos;
        bool     hasQuestTarget;
        XMFLOAT3 questTargetPos;
        FLOAT    radarRange;   // metres across the mini-radar radius (0 = outdoor default 35 m)
        XMFLOAT3 enemyPositions[MAX_HUD_ENEMY_PIPS];
        int      anomalyCount;
        XMFLOAT3 anomalyPositions[MAX_HUD_ANOMALY_PIPS];
        int      anomalyTypes[MAX_HUD_ANOMALY_PIPS];

        // Minimalist action HUD (separate from BACK debug overlay)
        bool     showGameHud;
        int      score;
        int      combo;
        int      targetsLeft;
        int      targetsTotal;
    };

    void Render(
        IDirect3DDevice9* dev,
        IDirect3DVertexDeclaration9* decl,
        IDirect3DVertexShader9* vs,
        IDirect3DPixelShader9* ps,
        UINT screenW,
        UINT screenH,
        const HudState& state);

    // Optional main menu backdrop state
    // this pass renders the amber-gray text block on top of it.
    struct MainMenuState
    {
        int  selected;          // 0 = new game .. 3 = exit
        bool continueEnabled;   // at least one valid save slot
        bool settingsOpen;      // НАСТРОЙКИ sub-menu active
        int  settingsSel;      // 0 = weather, 1 = telemetry, 2 = back
        int  weatherMode;       // 0..2 (ПОГОДА row value)
        bool debugOverlay;      // ТЕЛЕМЕТРИЯ row value
        char buildTime[32];
    };

    void RenderMainMenu(
        IDirect3DDevice9* dev,
        IDirect3DVertexDeclaration9* decl,
        IDirect3DVertexShader9* vs,
        IDirect3DPixelShader9* ps,
        UINT screenW,
        UINT screenH,
        const MainMenuState& s);
    // Optional compact Perf HUD runtime toggle (show_perf_hud in game_config.txt)
    bool GetPerfHud();
    void SetPerfHud(bool enabled);
}
