# U2Ray Engine

Чистый универсальный нативный 3D-движок для **Xbox 360** (**PowerPC**, **C++98**, **Direct3D 9 / Xenos**, **XAudio2**, XEDK 21256.3, Visual Studio 2010 SP1, 1280x720, zero-alloc в главном цикле).

## Архитектура ядра (`U2RayEngine/Engine/`)
- **Graphics:** `Renderer360` (D3D9, HLSL-шейдеры, процедурный **Skybox-купол** с солнечным диском, тени 512x512, **Frustum Culling** по AABB, материалы с UV-тайлингом, пара ближайших затухающих point lights на объект), `TextureManager360` (кэш `.dds` из `game:\Data\Textures\` с fallback 1x1).
- **Meshes (`.u2m`):** `MeshLoader360` — фиксированный пул (`MAX_MESHES = 16`) статических бинарных 3D-моделей (big-endian под PowerPC).
- **Particles:** `ParticlePool360` — фиксированный zero-alloc пул частиц (`MAX_PARTICLES = 128`) со вспышкой и искрами при попадании рейкаста (гравитация, отскок от пола, затухание).
- **Scene Format (`.u2s`):** `SceneLoader360` — zero-alloc загрузчик сцен (`MAX_SCENE_BOXES = 64`, `MAX_SCENE_MESHES = 32`, `MAX_SCENE_LIGHTS = 8`) с горячим переключением и логированием `free RAM before/after` в `u2ray_log.txt`.
- **Audio:** `Audio360` — XAudio2 с init-only парсером PCM `.wav` (`RIFF` → `fmt ` → `data`, 16-bit mono 22050 Hz, `LE → BE` byte-swap под PowerPC) и процедурным fallback.
- **Physics:** `Physics360` — AABB-коллизии со скольжением вдоль стен, гравитация, прыжок, `RaycastAABB`, `RaycastSphere`, `RaycastScene`.
- **Input:** `Input360` — опрос геймпада Xbox 360 (стики, триггеры, кнопки).
- **Debug UI:** `Hud360` / `DebugOverlay360` — переключаемый по `BACK` оверлей: `FPS`, `CPU / GPU ms`, `FREE RAM (MB)`, позиция камеры, текущая сцена, `CULL: REND / CULLED`, `CALLS / TRIS`.
- **App Layer:** `IGame360` и независимое демо `DemoSandbox360` (`game = sandbox` в `Data/game_config.txt`).

## Бинарный формат моделей `.u2m` и `Tools/obj_to_u2m.py`
Формат строго **big-endian (`>`)** под PowerPC Xbox 360:
- Заголовок (40 байт): `magic = "U2M1"`, `uint32 version = 1`, `uint32 vertexCount`, `uint32 indexCount`, `float boundsMin[3]`, `float boundsMax[3]`.
- Вершины (32 байта): `pos (3f)`, `normal (3f)`, `uv (2f)`.
- Индексы: `uint16`.

Конвертер (только стандартная библиотека Python 3):
```powershell
python Tools/obj_to_u2m.py input.obj U2RayEngine/Data/Meshes/output.u2m
```
Тестовые модели в `U2RayEngine/Data/Meshes/`: `pillar.u2m` (12-гранная колонна) и `crate.u2m` (ящик со скосами).

## Формат сцен `.u2s` (`U2RayEngine/Data/Scenes/`)
```text
ambient r g b
sun dirX dirY dirZ r g b
sky zenithR zenithG zenithB horizonR horizonG horizonB
point_light x y z range r g b
box x y z sx sy sz r g b [texture_id]
mesh x y z sx sy sz rotY r g b path.u2m [texture_id]
spawn x y z
```
Встроенные тестовые сцены (с fallback в коде): `demo_room.u2s` и `demo_arena.u2s`.

## Управление
- **LS / RS** — передвижение (со скольжением вдоль стен) / обзор
- **L3** — спринт
- **A** — прыжок (гравитация и приземление)
- **RT** — тест рейкаста, вспышка/искры частиц и отдача камеры (`pitch kick`)
- **Y / LB / RB** — переключение сцен `demo_room.u2s <-> demo_arena.u2s` на лету
- **BACK** — показать/скрыть Debug UI
- **BACK + START** — выход в Dashboard

## Сборка (`Release|Xbox 360`)
```powershell
& "C:\Windows\Microsoft.NET\Framework\v4.0.30319\MSBuild.exe" `
  "U2RayEngine\U2RayEngine.sln" `
  /p:Configuration=Release /p:Platform="Xbox 360" /t:Build /v:minimal
```
Пост-билд автоматически копирует `Release\U2RayEngine.xex` в `Build\default.xex`.
