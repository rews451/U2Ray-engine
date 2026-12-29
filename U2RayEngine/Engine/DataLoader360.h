#pragma once
#include "Engine/LevelTypes.h"

namespace DataLoader360
{
    void FillDefaultGameConfig(GameConfig& cfg);
    void FillDefaultLevelData(LevelData& lvl);

    // Zero-alloc load from game:\Data\... (falls back cleanly to defaults if missing)
    bool LoadGameConfig(GameConfig& cfg, const char* path = "game:\\Data\\game_config.txt");
    bool LoadLevelData(LevelData& lvl, const char* path = "game:\\Data\\cordon_level.txt");
}
