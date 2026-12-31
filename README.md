# U2Ray Engine

Нативный кросс-жанровый 3D-движок для **Xbox 360** (**PowerPC**, **C++98**, **Direct3D 9 / Xenos**, **XAudio2**, XEDK 21256.3, Visual Studio 2010 SP1, 1280x720, zero-alloc в главном цикле).

## Архитектура ядра (`U2RayEngine/Engine/`)
- **`Renderer360`** — Direct3D 9 / Xenos конвейер, процедурный **Skybox-купол** с солнечным диском, линейный/экспоненциальный атмосферный **туман**, плавный цикл смены времени суток, тени 512x512, **Frustum Culling** по AABB, материалы с UV-тайлингом и пара ближайших затухающих point lights на объект.
- **`MeshLoader360`** — фиксированный пул (`MAX_MESHES = 16`) бинарных статических 3D-моделей `.u2m` (**big-endian** под PowerPC).
- **`SceneLoader360`** — zero-alloc загрузчик текстовых сцен `.u2s` (`MAX_SCENE_BOXES = 64`, `MAX_SCENE_MESHES = 32`, `MAX_SCENE_LIGHTS = 8`) с горячим переключением и логированием `free RAM before/after` в `u2ray_log.txt`.
- **`Physics360`** — AABB-коллизии со скольжением вдоль стен, гравитация, прыжок, `RaycastAABB`, `RaycastSphere`, `RaycastScene`.
- **`ParticlePool360`** — фиксированный zero-alloc пул частиц (`MAX_PARTICLES = 128`): вспышка и разлёт искр с гравитацией, отскоком от пола и затуханием.
- **`TargetPool360`** — фиксированный пул интерактивных мишеней (`MAX_TARGETS = 32`): энерго-кубы (`mode=0`) и разрушаемые ящики (`mode=1`), HP, вспышка урона, взрыв на 24 частицы, `SCORE`, `COMBO` и быстрый рестарт раунда.
- **`TextureManager360`** — статический кэш `.dds` (`DXT1`/`DXT5`) из `game:\Data\Textures\` с автоматическим fallback 1x1.
- **`Audio360`** — XAudio2 с init-only парсером PCM `.wav` (`RIFF` → `fmt ` → `data`, 16-bit mono 22050 Hz, `LE → BE` byte-swap под PowerPC) и процедурным fallback.
- **`Hud360` / `DebugOverlay360`** — динамический прицел, хитмаркер, минималистичный игровой HUD (`HP`, `SCORE`, `COMBO`, `TARGETS`) и отдельный переключаемый по `BACK` Debug UI (`FPS`, `CPU/GPU ms`, `FREE RAM`, `CAM`, `CULL: REND/CULLED`, `CALLS/TRIS`).
- **`IGame360` / `DemoSandbox360`** — интерфейс сцены и независимое демо-приложение (`game = sandbox` в `Data/game_config.txt`).

## Бинарный формат моделей `.u2m`
Строго **big-endian (`>`)** под PowerPC Xbox 360:
- Заголовок (40 байт): `magic = "U2M1"`, `uint32 version = 1`, `uint32 vertexCount`, `uint32 indexCount`, `float boundsMin[3]`, `float boundsMax[3]`.
- Вершины (32 байта): `pos (3f)`, `normal (3f)`, `uv (2f)`.
- Индексы: `uint16`.

## Формат сцен `.u2s` (`U2RayEngine/Data/Scenes/`)
```text
ambient r g b
sun dirX dirY dirZ r g b
sky zenithR zenithG zenithB horizonR horizonG horizonB
fog r g b start end
point_light x y z range r g b
box x y z sx sy sz r g b [texture_id]
mesh x y z sx sy sz rotY r g b path.u2m [texture_id]
target x y z scale hp [mode]
spawn x y z
```
Встроенные сцены (с fallback в коде):
- `proving_ground.u2s` — процедурный многоуровневый полигон по умолчанию (колоннада `pillar.u2m`, укрытия `crate.u2m`, 8 ламп, 18 целей).
- `demo_room.u2s` — светлая тестовая комната.
- `demo_arena.u2s` — открытая закатная арена.

## Python-утилиты (`Tools/`, stdlib)
```powershell
# Конвертация .obj -> big-endian .u2m
python Tools/obj_to_u2m.py input.obj U2RayEngine/Data/Meshes/output.u2m

# Процедурная генерация полигона proving_ground.u2s
python Tools/gen_arena.py
```

## Управление (Xbox 360)
- **LS / RS** — передвижение (wall sliding + head bobbing) / обзор
- **L3** — спринт
- **A** — прыжок (гравитация и приземление)
- **RT** — выстрел/рейкаст (урон по мишеням, искры/взрывы, хитмаркер, отдача и screen shake)
- **X** — включить/выключить цикл смены времени суток
- **Y / LB / RB** — переключение сцен (`proving_ground.u2s` ↔ `demo_room.u2s` ↔ `demo_arena.u2s`)
- **START** — рестарт раунда (цели, очки, спавн)
- **BACK** — показать/скрыть Debug UI
- **BACK + START** — выход в Dashboard

## Сборка (`Release|Xbox 360`)
```powershell
& "C:\Windows\Microsoft.NET\Framework\v4.0.30319\MSBuild.exe" `
  "U2RayEngine\U2RayEngine.sln" `
  /p:Configuration=Release /p:Platform="Xbox 360" /t:Build /v:minimal
```
Пост-билд автоматически копирует `Release\U2RayEngine.xex` в `Build\default.xex`.
