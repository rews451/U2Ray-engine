# XenRay — U2Ray Engine v0.3.0

**Project: XenRay | Powered by U2Ray Engine**

Native **C++98 / Direct3D 9** 3D engine and *S.T.A.L.K.E.R.: Shadow of Chernobyl* (Cordon) port for **Xbox 360** (XEDK 21256.3, Visual Studio 2010 SP1, PowerPC Big-Endian, 1280×720, zero-alloc main loop, no new render targets / extra EDRAM cost).

---

## What's New in v0.3.0

### Universal 3D Engine Core
- **`Entity360`** (`Engine/Entity360.h/.cpp`) — static scene graph & entity pool (`MAX_ENTITIES = 256`, zero-alloc) with `Transform360` (`position`, `rotation`, `scale`, `parentIndex`), `UpdateWorldMatrices()`, `AABB`/`SPHERE` colliders, and `game:\Data\scene.txt` loader.
- **`Physics360`** (`Engine/Physics360.h/.cpp`) — additive universal primitives (`AABB360`, `Sphere360`, `Ray360`, `RayHit360`), `RaycastAABB`, `RaycastSphere`, `RaycastScene`, and `ResolveCharacterCapsule` (wall sliding + gravity) while preserving the existing world AABB API.
- **`Skinning360`** (`Engine/Skinning360.h/.cpp`) — PowerPC Big-Endian `.a360` skeleton/animation foundation (`MAX_BONES = 64`, 4 weights/vertex), CPU-safe `EvaluateBonePalette`, and safe fallback to procedural `NpcAnim360` poses when `.a360` clips are absent.
- **`Script360`** (`Engine/Script360.h/.cpp`) — zero-alloc data-driven event/trigger interpreter loading `game:\Data\scripts.txt` (`on_enter_zone <id> -> log / set_flag / open_dialogue / request_level`), fired without rebuilding `default.xex`.
- **`DebugDraw360`** (`Engine/DebugDraw360.h/.cpp`) — lightweight wireframe AABB/Sphere collider & local axis line renderer (`debug_colliders = 0/1`).
- **`Tools/blender_export_u2ray.py`** — Blender exporter converting Blender `Z-up` scenes into D3D9 `Y-up` `scene.txt` entities with automatic `AABB`/`SPHERE`/`NONE` collider detection.

### Gameplay & Presentation Systems
- **`LevelManager360`** (`Engine/LevelManager360.h/.cpp`) — `LevelDesc` metadata (`l01_escape`, `l05_bar`, `l03_agroprom`), `Data/levels.txt` transition triggers, `RequestLevelChange()` with safe missing-asset fallback, and one-shot `[MEM]` memory budget audit.
- **`SaveSystem360`** (`Engine/SaveSystem360.h/.cpp`) — 3-slot 108-byte v2 saves with configurable storage device (`save_device = game:\ | Usb0:\ | Hdd1:\`) and automatic fallback to `game:\Saves`.
- **`Renderer360`** (`Engine/Renderer360.h/.cpp`) — configurable atmosphere presets (`time_of_day = morning | day | overcast | evening`, `fog_start`, `fog_end`, `sky_rgb`) with automatic interior damping inside Sidorovich's bunker.
- **`Hud360`** (`Engine/Hud360.h/.cpp`) — optional compact **Perf HUD** (`show_perf_hud = 0/1`: FPS, avg/max ms, draw calls, tris, chunks, `save_device`, `time_of_day`), cutscene fade/subtitles, and branching dialogue panel.
- **`Cutscene360`** (`Engine/Cutscene360.h/.cpp`) — real-time smoothstep bunker intro cutscene with fade-in, Sidorovich monologue subtitles, and `Start`/`A` skip.
- **`Dialogue360`** (`Engine/Dialogue360.h/.cpp`) — data-driven branching dialogue tree (`Data/dialogues.txt`) with quest flags and NPC animation hooks.
- **`NpcAnim360`** (`Engine/NpcAnim360.h/.cpp`) — smooth-blended FSM (`ANIM_IDLE`, `ANIM_TALK`, `ANIM_GESTURE`, `ANIM_SIT`), ±45° player look-at, and procedural secondary motion.
- **`Viewmodel360`** (`Engine/Viewmodel360.h/.cpp`) — first-person viewmodel controller (`VM_NONE`, `VM_PM`, `VM_AK`), figure-8 walk bob, sway, sprint tilt, reload (`X`), recoil (`RT`), land kick, and anti-wall-clipping depth viewport (`MinZ=0.0, MaxZ=0.1`).

---

## `Data/game_config.txt` Keys
```ini
time_of_day = overcast      # morning | day | overcast | evening
fog_start = 18.0
fog_end = 135.0
sky_rgb = 0.22 0.27 0.24
save_device = game:\        # game:\ | Usb0:\ | Hdd1:\
show_perf_hud = 0           # 0 | 1
debug_colliders = 0         # 0 | 1
```

## Xbox 360 Deploy Checklist (`E:\Games\StalkerRemake\`)
- [ ] `Build\default.xex` -> `E:\Games\StalkerRemake\default.xex`
- [ ] `Stalker360_Native\Data\game_config.txt` -> `E:\Games\StalkerRemake\Data\game_config.txt`
- [ ] `Stalker360_Native\Data\levels.txt` -> `E:\Games\StalkerRemake\Data\levels.txt`
- [ ] `Stalker360_Native\Data\dialogues.txt` -> `E:\Games\StalkerRemake\Data\dialogues.txt`
- [ ] `Stalker360_Native\Data\scene.txt` -> `E:\Games\StalkerRemake\Data\scene.txt`
- [ ] `Stalker360_Native\Data\scripts.txt` -> `E:\Games\StalkerRemake\Data\scripts.txt`

## Note on Branding
The game/project name and startup splash screen remain **XenRay**, while the underlying game engine is **U2Ray Engine**.
