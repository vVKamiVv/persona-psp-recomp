<div align="center">

<img src="docs/readme/hero.svg" width="100%" alt="Persona PSP recomp. Shin Megami Tensei: Persona, PSP, ULUS-10432. Persona, rebuilt to run natively on your PC: the PSP remake, recompiled ahead of time into a native program, with no emulator in between and a GPU renderer for sharper pictures.">

<a href="https://github.com/vVKamiVv/persona-psp-recomp/releases/latest"><img src="docs/readme/button-download.svg" height="44" alt="Download"></a>
<a href="#building-from-source"><img src="docs/readme/button-build.svg" height="44" alt="Build it yourself"></a>
<a href="https://github.com/vVKamiVv/persona-psp-recomp/issues"><img src="docs/readme/button-issues.svg" height="44" alt="Report an issue"></a>

</div>

# Persona PSP recomp

Website: [vvkamivv.github.io/persona-psp-recomp](https://vvkamivv.github.io/persona-psp-recomp/), with screenshots.

*Shin Megami Tensei: Persona* (PSP, ULUS-10432), recompiled into a native PC program. Built on
[psprecomp](https://github.com/sp00nznet/psprecomp) through a [fork](https://github.com/vVKamiVv/psprecomp)
whose fixes are offered upstream ([#43](https://github.com/sp00nznet/psprecomp/pull/43) to
[#46](https://github.com/sp00nznet/psprecomp/pull/46)).

> [!NOTE]
> **Work in progress.** Tested from a new game into the other world's St. Hermelin.

> [!TIP]
> **You bring the game.** Nothing from the game is in this repository or its releases; the launcher
> builds it from your own disc image.

<img src="docs/readme/stripes.svg" width="100%" alt="">

## Play

1. From the [latest release](https://github.com/vVKamiVv/persona-psp-recomp/releases/latest):
   - **Windows:** `Persona-Setup.exe`. The zip is a portable copy.
   - **Linux:** `Persona-x86_64.AppImage`.
   - **macOS** (Apple Silicon): the `macos-arm64` zip. The first start is blocked once: allow it in System Settings,
     Privacy & Security.

   [RecompLauncher](https://recomplauncher.com) can install it too.
2. On **Setup**, choose your `.iso` of the US release (ULUS-10432). The game is built in about a minute.
3. Press **Play**.

Needs 64-bit Windows 10 or later, a Linux with glibc 2.35 or later (Ubuntu 22.04, SteamOS) or macOS 11 or later,
and about 1.4 GB of disk space. Saves and settings are kept in `%APPDATA%\Persona PSP Recomp` on Windows (also
after uninstalling), `~/.local/share/persona-psp-recomp` on Linux and
`~/Library/Application Support/Persona PSP Recomp` on macOS.

**Mods** from [GameBanana](https://gamebanana.com/games/12961) go on the launcher's Mods screen, as their `.zip`,
`.7z` or folder: texture packs, replacement files and `.xdelta` patches. Each mod is a folder in `mods` beside the
saves (under RecompLauncher, its "Open Mods Folder"). Mods that change the game's code (a patched EBOOT) aren't
supported.

<img src="docs/readme/stripes.svg" width="100%" alt="">

## What the port adds

<img src="docs/readme/features.svg" width="100%" alt="8×: the GPU renderer draws up to 8 times the PSP's 480×272, with MSAA and no dithering. 60+: in-between frames follow the game's own camera on displays above 60 Hz. 0.997: at 1× the GPU draws what the software renderer does, which matches PPSSPP across 78 scenes. 2-way: saves from PPSSPP can be imported.">

<img src="docs/readme/stripes.svg" width="100%" alt="">

## Status

*How far the moon has turned.* Last tested 2026-12-09, on Windows 11.

| Area | State | |
|---|:-:|---|
| <img src="docs/readme/moon-full.svg" width="22" align="top" alt=""> **Launcher** | <img src="docs/readme/bar-works.svg" width="90" alt=""><br>Works | Install, setup from the disc image, play and uninstall. Self-update is first tried from v0.1.0 to v0.1.1. |
| <img src="docs/readme/moon-full.svg" width="22" align="top" alt=""> **Boot, title screen, menus** | <img src="docs/readme/bar-works.svg" width="90" alt=""><br>Works |  |
| <img src="docs/readme/moon-half.svg" width="22" align="top" alt=""> **Story** | <img src="docs/readme/bar-limits.svg" width="90" alt=""><br>With limits | From a new game through SEBEC into the other world's St. Hermelin, the Velvet Room included. |
| <img src="docs/readme/moon-new.svg" width="22" align="top" alt=""> **The rest of the game** | <img src="docs/readme/bar-none.svg" width="90" alt=""><br>Not tested | Reports are welcome. |
| <img src="docs/readme/moon-full.svg" width="22" align="top" alt=""> **Saves** | <img src="docs/readme/bar-works.svg" width="90" alt=""><br>Works | Agastya Tree saves, loading and Suspend. |
| <img src="docs/readme/moon-full.svg" width="22" align="top" alt=""> **PPSSPP saves** | <img src="docs/readme/bar-works.svg" width="90" alt=""><br>Works | Imported from the launcher's Saves screen. |
| <img src="docs/readme/moon-full.svg" width="22" align="top" alt=""> **System dialogs** | <img src="docs/readme/bar-works.svg" width="90" alt=""><br>Works | The save list and messages, with the firmware's "Saving…" and "completed" screens. |
| <img src="docs/readme/moon-full.svg" width="22" align="top" alt=""> **Graphics** | <img src="docs/readme/bar-works.svg" width="90" alt=""><br>Works | The GPU renderer; software when no GPU backend starts. |
| <img src="docs/readme/moon-full.svg" width="22" align="top" alt=""> **Music and sound** | <img src="docs/readme/bar-works.svg" width="90" alt=""><br>Works |  |
| <img src="docs/readme/moon-full.svg" width="22" align="top" alt=""> **Movies** | <img src="docs/readme/bar-works.svg" width="90" alt=""><br>Works |  |
| <img src="docs/readme/moon-half.svg" width="22" align="top" alt=""> **Mods** | <img src="docs/readme/bar-limits.svg" width="90" alt=""><br>With limits | Texture packs, replacement files and `.xdelta` patches; tried with GameBanana mods, not played through. |
| <img src="docs/readme/moon-new.svg" width="22" align="top" alt=""> **Linux and macOS** | <img src="docs/readme/bar-none.svg" width="90" alt=""><br>Not tested | Built and link-checked in CI; not played yet. Reports are welcome. |

Details are in [docs/research.md](docs/research.md).

<img src="docs/readme/stripes.svg" width="100%" alt="">

## Renderer

*Two ways to see Mikage-cho.* The GPU renderer,
[BaiserPortableRenderer](https://github.com/vVKamiVv/BaiserPortableRenderer), draws the game; psprecomp's software
renderer, the reference, takes over when no GPU backend starts. The GPU renderer is a project of its own, so other
PSP recomps can use it.

| GPU renderer (Direct3D 12, Vulkan or Metal) | Software renderer |
|---|---|
| Up to 8× the resolution, with MSAA | 480×272, as on the PSP |
| The same picture as the software at 1×, pixel for pixel | Matches PPSSPP at 0.997 over 78 scenes |
| Smooth gradients, anisotropic filtering, in-between frames above 60 Hz, texture packs | |

All of it is set on the launcher's Graphics screen.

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

**Can I play it start to finish?** Not tested past SEBEC yet. Reports are welcome.

**Why recompile instead of emulate?** The game runs as a native program, which leaves room for higher
resolutions and frame rates.

**Why does setup build the game on my PC?** The program is made from the game's own code, which
can't be shared.

**Do my PPSSPP saves carry over?** Yes, from the launcher's Saves screen.

**Linux, Steam Deck or Mac?** Yes: an AppImage for Linux and an app for Apple Silicon Macs, both new and
not played through yet.

**How can I help?** Play past SEBEC and [report](https://github.com/vVKamiVv/persona-psp-recomp/issues) what breaks.

<img src="docs/readme/stripes.svg" width="100%" alt="">

## Building from source

To work on the port, [docs/building.md](docs/building.md) shows how to build it from your own EBOOT, and
[docs/running.md](docs/running.md) covers its options, scripted runs, debugging and comparing with PPSSPP.
What was found along the way is in [docs/research.md](docs/research.md).

## License

The code in this repository is MIT-licensed; see [LICENSE](LICENSE). What the releases carry from
others, and under which licences, is in [launcher/THIRD-PARTY.txt](launcher/THIRD-PARTY.txt). The license does not cover the
game, its data, or any code generated from it. Those remain the property of their owners.
psprecomp (in `external/psprecomp`) is MIT-licensed under its own notice.

A fan project, not affiliated with or endorsed by Atlus or SEGA. *Shin Megami Tensei: Persona* is
their trademark. No game data is distributed here.
