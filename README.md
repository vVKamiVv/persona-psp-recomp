<img src="docs/readme/hero.svg" width="100%" alt="Persona PSP recomp. Shin Megami Tensei: Persona, PSP, ULUS-10432. Persona, rebuilt to run natively on your PC: recompiled ahead of time into a native program, with no emulator and a GPU renderer for sharper pictures.">

<a href="https://recomplauncher.com/game/persona-psp-recomp"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

# Persona PSP recomp

Shin Megami Tensei: Persona for the PSP (ULUS-10432), recompiled into a native program for Windows, Linux and
Apple Silicon Macs. No emulator runs it, and a GPU renderer draws it at up to 8 times the PSP's resolution.

Built on [psprecomp](https://github.com/sp00nznet/psprecomp) through a [fork](https://github.com/vVKamiVv/psprecomp)
whose fixes are offered upstream ([#43](https://github.com/sp00nznet/psprecomp/pull/43) to
[#46](https://github.com/sp00nznet/psprecomp/pull/46)).

[Download](https://github.com/vVKamiVv/persona-psp-recomp/releases/latest) ·
[Website and screenshots](https://vvkamivv.github.io/persona-psp-recomp/) ·
[Report an issue](https://github.com/vVKamiVv/persona-psp-recomp/issues)

> [!NOTE]
> **Work in progress.** Tested from a new game into the other world's St. Hermelin.

> [!TIP]
> **You bring the game.** Nothing from the game is in this repository or its releases; the launcher builds it from your own disc image.

<img src="docs/readme/stripes.svg" width="100%" alt="">

## Play

1. From the [latest release](https://github.com/vVKamiVv/persona-psp-recomp/releases/latest):
   - **Windows:** `Persona-Setup.exe`. The zip is a portable copy.
   - **Linux:** `Persona-x86_64.AppImage`.
   - **macOS** (Apple Silicon): the `macos-arm64` zip. The first start is blocked once: allow it in System Settings,
     Privacy & Security.

   [RecompLauncher](https://recomplauncher.com/game/persona-psp-recomp) can install it too.
2. On **Setup**, choose your `.iso` of the US release (ULUS-10432). The launcher builds the game in about a minute.
3. Press **Play**.

**System requirements.** Allow 2 GB of free disk space (about 1.4 GB on Windows and macOS), or 4 GB for disc mods
and texture packs. Setup keeps a copy of the disc image (about 0.8 GB).

- **Windows:** 64-bit Windows 10 or 11, a dual-core x86-64 CPU (quad-core recommended), 4 GB of RAM (8 GB
  recommended), and a Direct3D 12 or Vulkan 1.0 GPU. The game falls back to 480×272 software rendering if no GPU
  backend starts.
- **Linux:** 64-bit Linux with glibc 2.35 or later (Ubuntu 22.04, SteamOS), a dual-core x86-64 CPU (quad-core
  recommended), 4 GB of RAM (8 GB recommended), and a Vulkan 1.0 GPU.
- **macOS:** macOS 11 or later on Apple Silicon (M1 or newer) with 8 GB of RAM and Metal. Intel Macs are not
  supported.

For higher settings on Windows and Linux, a GPU with 2 GB of video memory (VRAM) is recommended (4 GB for 8× scale
with 8× anti-aliasing and texture packs).

**Saves and settings.** The launcher stores them in `%APPDATA%\Persona PSP Recomp` on Windows (kept after
uninstalling), `~/.local/share/persona-psp-recomp` on Linux, and
`~/Library/Application Support/Persona PSP Recomp` on macOS.

**Mods** from [GameBanana](https://gamebanana.com/games/12961): the launcher's GameBanana screen lists Persona's
mods and downloads a mod's files, Google Drive and MEGA links included. When a site turns the download away, the
launcher opens the link in your browser, and an **Add** button puts the file in Mods once it is in Downloads. You
can also add a `.zip`, `.7z` or folder on the Mods screen. Texture packs, replacement files and `.xdelta` patches
work. Each mod is a folder in `mods` beside the saves (under RecompLauncher, its "Open Mods Folder"). On the Mods
screen, the arrows set which mod wins when two change the same file (the higher one), and the bin icon deletes a
mod for good. Installing or adding a mod that is already there replaces it. Several EBOOT (game program) mods can be built in
together; where two change the same part of the game's code, the higher one keeps it, and the Mods screen says so.

Mods that patch the game's program (EBOOT) or the whole disc image are built into the game during setup. Each
starts switched off. Turning it on shows a warning, because the mod's code runs on your PC with your account's
rights. After switching one on or off, press **Build again** on the Mods screen before you play. When a mod has
several patches for the same file, such as one per frame rate, pick the one you want in the list under it. A disc
mod keeps a patched copy of the disc image, so it needs that much more disk space. Only this port's own launcher can turn
these mods on; RecompLauncher can't.

**Achievements** from [RetroAchievements](https://retroachievements.org): sign in on the launcher's Achievements
screen. The game's set runs in casual mode, and unlocks show in the top-right corner of the game. Only the sign-in
token is kept, in `retroachievements.json` beside the saves, never the password. Mods that replace or patch the
game's files pause achievements, and so do mods built into the game; texture packs don't.

**Dungeon battles**, on the launcher's Options screen, sets how many steps you walk in a
dungeon before a random battle can happen. The game counts 9 to 12 steps; the choices are ×½, Normal, ×2, ×4, ×6
and ×8 of that. After those steps, battles come as often as in the original. The city map is not affected. The
choice applies the next time you press Play. The idea comes from Megaflan's
[Persona Encounter Mod](https://www.romhacking.net/hacks/6599/); none of its files are used.

**Dungeon frame rate**, on the same screen, sets how fast first-person dungeons run. The game runs them at about
40 frames a second, unevenly; the choices are a steady 30, 20 like the PlayStation original, or 60. The game moves
a set step each frame, so 60 also doubles the walking speed. The idea comes from Quantum_Dog's
[Persona 1 FPS mod](https://gamebanana.com/mods/534851); this setting uses none of its files. The mod itself can
be built into the game as an EBOOT mod; such a build starts, but has not been played through.

**Sound** has its own screen in the launcher, with sliders for the overall volume, music, sound effects and movies.
You can also turn off the echo on effects. If the sound crackles, try the larger sound buffer; everything is then
heard slightly later. Changes apply the next time you press Play.

<img src="docs/readme/stripes.svg" width="100%" alt="">

## What the port adds

<img src="docs/readme/features.svg" width="100%" alt="8×: the GPU renderer draws up to 8 times the PSP's 480×272, with MSAA and no dithering. 60+: in-between frames follow the game's own camera on displays above 60 Hz. 0.997: at 1× the GPU draws what the software renderer does, which matches PPSSPP across 21 scenes. Import: saves from PPSSPP can be imported.">

<img src="docs/readme/stripes.svg" width="100%" alt="">

## Status

*How far the moon has turned.* Last tested 2026-12-24, on Windows 11.

| Area | State | Notes |
|---|---|---|
| **Launcher** | 🌕 Works | Install, setup from the disc image, play and uninstall. |
| **Boot, title screen, menus** | 🌕 Works | |
| **Story** | 🌓 With limits | From a new game through SEBEC into the other world's St. Hermelin, the Velvet Room included. |
| **The rest of the game** | 🌑 Not tested | Reports are welcome. |
| **Saves** | 🌕 Works | Agastya Tree saves, loading and Suspend. |
| **PPSSPP saves** | 🌕 Works | Imported from the launcher's Saves screen. |
| **System dialogs** | 🌕 Works | The save list and messages, with the firmware's "Saving…" and "completed" screens. |
| **Graphics** | 🌕 Works | The GPU renderer; software when no GPU backend starts. |
| **Music and sound** | 🌕 Works | |
| **Movies** | 🌕 Works | |
| **Mods** | 🌓 With limits | Texture packs, replacement files, `.xdelta` patches, and EBOOT and disc mods built in at setup; installed from the GameBanana screen, Google Drive and MEGA. The Music Restoration disc mod played its music; not played through. |
| **RetroAchievements** | 🌕 Works | Casual mode: sign-in, the set and unlocks in play. |
| **Linux and macOS** | 🌑 Not tested | Built and link-checked in CI; not played yet. Reports are welcome. |

Details are in [docs/research.md](docs/research.md).

<img src="docs/readme/stripes.svg" width="100%" alt="">

## Renderer

*Two ways to see Mikage-cho.* The GPU renderer,
[BaiserPortableRenderer](https://github.com/vVKamiVv/BaiserPortableRenderer), draws the game; psprecomp's software
renderer, the reference, takes over when no GPU backend starts. The GPU renderer is a project of its own, so other
PSP recomps can use it.

| GPU renderer (Direct3D 12, Vulkan or Metal) | Software renderer |
|---|---|
| Up to 8× the resolution, with MSAA (smoothed edges) | 480×272, as on the PSP |
| The same picture as the software at 1×, pixel for pixel | Matches PPSSPP at 0.997 over 78 pictures from 21 scenes |
| Smooth gradients, anisotropic filtering, in-between frames above 60 Hz, texture packs | |

All of it is set on the launcher's Options screen.

<img src="docs/readme/stripes.svg" width="100%" alt="">

## Controls

| PSP | Keyboard | Gamepad |
|---|---|---|
| D-pad | Arrow keys | D-pad |
| ✕ | Z | South (A) |
| ○ | X | East (B) |
| □ | A | West (X) |
| △ | S | North (Y) |
| L / R | Q / W | Shoulders and triggers |
| Start / Select | Enter / Backspace | Start / Back |
| Analog stick | | Left stick |

F11 turns borderless fullscreen on and off, and Alt+Enter exclusive fullscreen at the desktop's mode. F2 cycles the
scaling: sharp bilinear (the default: whole pixels, then smoothed to fill the window), nearest or linear. Any gamepad
SDL3 knows works, mapped by position.

<img src="docs/readme/stripes.svg" width="100%" alt="">

## Questions

**Is the game included?** No. You need your own PSP copy.

**Can I play it start to finish?** Not tested yet. It works from a new game through SEBEC into the other world's
St. Hermelin; the rest hasn't been tried. Reports are welcome.

**Why recompile instead of emulate?** The game runs as a native program, which leaves room for higher
resolutions and frame rates.

**Why does setup build the game on my PC?** The program is made from the game's own code, which
can't be shared.

**Do my PPSSPP saves carry over?** Yes, from the launcher's Saves screen.

**Linux, Steam Deck or Mac?** Yes: an AppImage for Linux and an app for Apple Silicon Macs, both new and
not played through yet.

**How can I help?** Play past the other world's St. Hermelin and
[report](https://github.com/vVKamiVv/persona-psp-recomp/issues) what breaks.

<img src="docs/readme/stripes.svg" width="100%" alt="">

## Building from source

To work on the port, [docs/building.md](docs/building.md) shows how to build it from your own EBOOT, and
[docs/running.md](docs/running.md) covers its options, scripted runs, debugging and comparing with PPSSPP.
What was found along the way is in [docs/research.md](docs/research.md).

## License

The code in this repository is MIT-licensed; see [LICENSE](LICENSE). What the releases carry from
others, and under which licences, is in [launcher/THIRD-PARTY.txt](launcher/THIRD-PARTY.txt). The license does not cover the
game, its data, or any code generated from it. Those remain the property of their owners.
psprecomp (in `external/psprecomp`) is MIT-licensed under its own notice. Achievements are powered by
[RetroAchievements](https://retroachievements.org), through the
[RecompAchievements SDK](https://github.com/elripalda/RecompAchievements) (in `external/RecompAchievements`).

A fan project, not affiliated with or endorsed by Atlus or SEGA. *Shin Megami Tensei: Persona* is
their trademark. No game data is distributed here.
