# Vipern

**Vipern** is a shader-only launcher for **Minecraft Bedrock on Windows**. It installs and
activates the bundled **Newb Classic** RenderDragon shader, injects the Vipern material loader
into the running game, and keeps Minecraft on the **Fancy** graphics mode the forward shader
needs. No Vibrant Visuals and no combat automation.

![Vipern](assets/vipern.png)

## Features

- **Newb Classic v16.57** shader, rebuilt for current Bedrock with a custom realistic
  atmosphere: violet dawn zenith, orange horizon, peach sunset edge, golden sunlight,
  stronger cloud shadows, godrays and galaxy stars.
- **Actions & Stuff 1.1.39** bundled in **Vanilla Experience** mode (animations, mobs and
  held items only). Blocks, menus and the main-menu panorama stay vanilla.
- **One merged pack** — the shader and the animations ship as a single resource pack
  (`Vipern Shader + Actions & Stuff`), so they can never override each other. Vipern
  installs it, activates it in Global Resources and removes the old separate packs.
- Actions & Stuff's animations, models, entity files and render controllers are unpacked
  from its `.brarchive` containers into normal resource-pack folders. That keeps the pack
  on the `format_version 2` manifest that this Bedrock build actually loads, instead of
  the `pack_optimization_version` manifest it rejects.
- **No face blink** — the A&S expression blink is disabled, so player faces look normal.
- One-click **Inject Shader**, and the **Play** button launches Minecraft *and* injects, so
  you never get animations without the shader. Auto-inject is **on by default**, so starting
  Minecraft from the Start menu or Xbox app while Vipern is open is injected automatically.
- **Always re-armed.** Each launch re-activates the pack in Global Resources and removes
  stale old shader packs from individual worlds, so a world can't silently override Vipern.
- **Fancy** graphics mode is forced so the forward shader actually loads.
- **Optional 3D minimap** (`Settings → 3D MINIMAP`). It ships as its **own separate resource
  pack** with its own UUID, so it can be switched on and off without touching the shader or
  the animations. Turning it off removes it from Global Resources and deletes the installed
  copy. Its `pbr` capability is stripped so it can never switch Vibrant Visuals on.
- Bundled packs are installed **and refreshed** automatically when a new version ships.
- **Automatic updates** from GitHub Releases, with a manual *Check for updates* action.

## Requirements

- Windows 10 or 11, 64-bit.
- Minecraft Bedrock Edition (Windows) **1.26.60 or newer**.
- The shader pack targets **Direct3D / RenderDragon on Windows** only.

## Install

1. Download **`VipernSetup.exe`** from [Releases](../../releases/latest).
2. Run it. The installer is per-user and does not need administrator rights:
   it installs to `%LOCALAPPDATA%\Programs\Vipern`.
3. Open Vipern, then click **Inject Shader** or **Play**. Auto-inject is on by default, so
   launching Minecraft any other way while Vipern is open also injects the shader.
4. Keep **Graphics Mode on Fancy**. Vipern switches it automatically and turns Vibrant
   Visuals off, because the forward RenderDragon shader cannot run with Vibrant Visuals.

Settings live in `%LOCALAPPDATA%\Vipern\settings.ini` and survive upgrades and uninstalls.
Logs are written to `%LOCALAPPDATA%\Vipern\launcher.log`.

## Update

Vipern checks `shelby1ex/Vipern---minecraft-bedrock-shader-and-animation-injector` on
GitHub for the latest release when it starts. When a newer `VipernSetup.exe` is published,
the footer offers **Install update**; Vipern downloads it to `%TEMP%`, runs the installer
silently, and closes itself. You can also check manually from the footer or disable the
automatic check in Settings.

## Command line

```bat
Vipern.exe --setup-shader    Remount packs, global resources and Fancy mode
Vipern.exe --inject-shader   Inject the shader into a running game (or launch it)
Vipern.exe --launch          Launch Minecraft
Vipern.exe --check-update    Exit 0 = up to date, 10 = update available, 2 = error
Vipern.exe --update-now      Download and install the latest update silently
```

## Build from source

Launcher (MSVC 2022 Build Tools):

```bat
build_launcher.bat
```

Installer (Inno Setup 6):

```bat
"C:\Program Files (x86)\Inno Setup 6\ISCC.exe" installer\Vipern.iss
```

The shader source is in `shader-src/newb-x-mcbe` (Newb X by [devendrn](https://github.com/devendrn/newb-x-mcbe),
MIT). Rebuild the pack with `python tool pack -p windows` inside that folder.

## Notes

- Vipern is for **offline / singleplayer** use. It does not automate combat.
- **Actions & Stuff** is made by **Oreville Studios Ltd** and is bundled here for the
  Vanilla Experience animations. All rights to that pack belong to its authors.
- **Newb X** is MIT-licensed. The custom sky, lighting and color tuning in this repository
  are Vipern's changes to that source.
- This project is not affiliated with Mojang, Microsoft, Oreville Studios or devendrn.
