Разработка ведется с использованием ИИ-агентов (human-in-the-loop): архитектура, постановка задач, проверка на реальном железе Xbox 360 и отладка по логам выполняются вручную.

!\[XENRAY Logo](docs/xenray\_logo.jpg)



\# XENRAY Engine (Xbox 360)



Lightweight native \*\*C++98 / D3D9 (Xenos)\*\* game engine and offline asset pipeline built for modded \*\*Xbox 360 (Freeboot / RGH)\*\* consoles.



> \\\\\\\\\\\\\\\*\\\\\\\\\\\\\\\*Disclaimer:\\\\\\\\\\\\\\\*\\\\\\\\\\\\\\\* This repository contains \\\\\\\\\\\\\\\*\\\\\\\\\\\\\\\*engine source code and tooling only\\\\\\\\\\\\\\\*\\\\\\\\\\\\\\\*. No copyrighted game assets, SDK libraries, or compiled binaries are included.



\---



\## Key Features



\- \*\*Strict C++98 \& Zero-Alloc Main Loop:\*\* Built with the console's PowerPC Big-Endian architecture and tight memory budget in mind.

\- \*\*Custom D3D9 / Xenos Renderer (`Renderer360`):\*\* Fast mesh rendering, dynamic point/ambient lighting, splash screen support (`STATE\\\\\\\\\\\\\\\_SPLASH\\\\\\\\\\\\\\\_INTRO`), and custom HLSL shader support.

\- \*\*Compact Binary Formats:\*\*

&#x20; - `.m360` — custom lightweight mesh format with pre-baked skeletal poses.

&#x20; - `.t360` — custom texture format tailored for Xbox 360.

\- \*\*Audio \& Input (`Audio360`, `Input360`):\*\* Low-overhead sound playback and gamepad input handling with edge-detection and debouncing (`SuppressPressed`).

\- \*\*Minimal Save System (`SaveSystem360`):\*\* Compact, fixed-size binary save structure.

\- \*\*Offline Python Pipeline (`Scripts/`):\*\* Tools for converting and inspecting assets, baking skeletal poses from `.ogf`/`.omf` files, and running collision/geometry simulations before deploying to hardware.



\## Project Structure



```text

XENRAY-Engine/

├── Engine/          # Core subsystems (Renderer360, Audio360, Input360, Hud360, SaveSystem360)

├── Scripts/         # Offline Python converters, pose bakers, and validation scripts

├── Main.cpp         # Entry point, 60 Hz loop, splash screen state machine

└── \\\\\\\\\\\\\\\*.sln / .vcxproj # Visual Studio 2010 / Xbox 360 project files




