<div align="center">

<img src="docs/readme/hero.svg" width="100%" alt="Persona PSP recomp. Shin Megami Tensei: Persona, PSP, ULUS-10432. Persona, rebuilt to run natively on your PC: the PSP remake, recompiled ahead of time into a native program, with no emulator in between and an optional GPU renderer for sharper pictures.">

<a href="https://github.com/vVKamiVv/persona-psp-recomp/releases/latest"><img src="docs/readme/button-download.svg" height="44" alt="Download for Windows"></a>
<a href="#building-from-source"><img src="docs/readme/button-build.svg" height="44" alt="Build it yourself"></a>
<a href="https://github.com/vVKamiVv/persona-psp-recomp/issues"><img src="docs/readme/button-issues.svg" height="44" alt="Report an issue"></a>

</div>

# Persona PSP recomp

*Shin Megami Tensei: Persona* (PSP, ULUS-10432), recompiled ahead of time into a native Windows
program that also builds on Linux. It is built on [psprecomp](https://github.com/sp00nznet/psprecomp).
The submodule tracks a fork ([vVKamiVv/psprecomp](https://github.com/vVKamiVv/psprecomp), branch
`persona`) that carries the psprecomp fixes found with this game. Those fixes are offered upstream in
[sp00nznet/psprecomp#43](https://github.com/sp00nznet/psprecomp/pull/43) to
[#46](https://github.com/sp00nznet/psprecomp/pull/46).

> [!NOTE]
> **Work in progress.** The game has been played from a new game through SEBEC into the other
> world's St. Hermelin; the rest of the story has not been tried yet (2026-12-09). See
> [Status](#status).

> [!TIP]
> **You bring the game.** No ISO, EBOOT, asset or code generated from the game is in this repository
> or its releases. The launcher builds the game on your PC from your own disc image; it decrypts the
> disc's executable itself, with the PSP system's own keys, which it carries.

<img src="docs/readme/stripes.svg" width="100%" alt="">

## Play

1. Download `Persona-Setup.exe` from the [latest release](https://github.com/vVKamiVv/persona-psp-recomp/releases/latest)
   and run it. It installs Persona for you alone, without administrator rights, and keeps itself up
   to date. [RecompLauncher](https://recomplauncher.com) users can install it from there
   instead; unzipped by hand, `Persona-<version>-windows-x64.zip` is a portable copy, which doesn't
   update itself.
2. On the launcher's **Setup** screen, choose your disc image: an `.iso` of the US release
   (ULUS-10432) dumped from your own UMD. Compressed images (`.cso`, `.chd`) need decompressing first.
   The launcher checks it, decrypts the game's executable, recompiles it to C and builds the game
   with the compiler it ships ([zig](https://ziglang.org)), in about a minute.
3. Press **Play**.

Needs 64-bit Windows 10 or later and about 1.4 GB of disk space: the launcher and its compiler, the
game it builds and a copy of your disc image, which the game reads from. After the launcher updates
itself, the game is built again from that copy: the Setup screen has it chosen already, so press
**Build** (through RecompLauncher this happens on its own). A rebuild needs room for a second copy of
the disc image (about 0.8 GB more) while it runs. The launcher is installed in
`%LOCALAPPDATA%\Programs\Persona PSP Recomp` unless you choose another folder; the game, saves,
settings and logs are in `%APPDATA%\Persona PSP Recomp` (a `portable.txt` beside the launcher keeps
them in `data\` there instead; through RecompLauncher they are in the folder it gives the game).
Uninstalling from Installed apps removes the launcher, the game and the copy of the disc image;
saves, settings and logs stay.

<img src="docs/readme/stripes.svg" width="100%" alt="">

## What the port adds

*The same game, running as a native program.*

<img src="docs/readme/features.svg" width="100%" alt="8×: the GPU renderer draws up to 8 times the PSP's 480×272, with MSAA and no dithering. 60+: in-between frames follow the game's own camera on displays above 60 Hz. 0.997: the software renderer, the default, matches PPSSPP across 78 scenes; title screens match exactly. 2-way: saves from PPSSPP can be imported.">

Every change from the PSP is a setting, off by default: the original picture is always one setting away.

<img src="docs/readme/stripes.svg" width="100%" alt="">

## Status

*How far the moon has turned.* Last tested 2026-12-09, on Windows 11. A full moon works, a half moon
works with limits, a new moon hasn't been tested.

| Area | State | |
|---|:-:|---|
| <img src="docs/readme/moon-half.svg" width="22" align="top" alt=""> **Launcher and setup** | <img src="docs/readme/bar-limits.svg" width="90" alt=""><br>With limits | Setup from the disc image and starting the game work, on Windows. The installer screens and self-update have not been tried on a published release yet. |
| <img src="docs/readme/moon-full.svg" width="22" align="top" alt=""> **Boot, title screen, menus** | <img src="docs/readme/bar-works.svg" width="90" alt=""><br>Works | Run in a window and headless. |
| <img src="docs/readme/moon-half.svg" width="22" align="top" alt=""> **Story** | <img src="docs/readme/bar-limits.svg" width="90" alt=""><br>With limits | Played from a new game through St. Hermelin, Mikage Hospital, the city map, the Underground Passage and SEBEC to its boss, then into the other world's St. Hermelin, with their battles, menus and saves. The Velvet Room has been tested (item 51). |
| <img src="docs/readme/moon-new.svg" width="22" align="top" alt=""> **The rest of the game** | <img src="docs/readme/bar-none.svg" width="90" alt=""><br>Not tested | Not tested yet. Reports are welcome. |
| <img src="docs/readme/moon-full.svg" width="22" align="top" alt=""> **Saves** | <img src="docs/readme/bar-works.svg" width="90" alt=""><br>Works | Saving at the Agastya Tree, loading and Suspend/CONTINUE work; saves are plain files in `extracted/ms/PSP/SAVEDATA/`. |
| <img src="docs/readme/moon-full.svg" width="22" align="top" alt=""> **PPSSPP saves** | <img src="docs/readme/bar-works.svg" width="90" alt=""><br>Works | Imported on request (the launcher's Saves screen, or `PERSONA_IMPORT_PPSSPP`, see [Running](#running)). |
| <img src="docs/readme/moon-half.svg" width="22" align="top" alt=""> **System dialogs** | <img src="docs/readme/bar-limits.svg" width="90" alt=""><br>With limits | The save/load slot list and Yes/No messages are drawn over the game in a built-in pixel font (ASCII only; other characters show as `?`); the firmware's "Saving…" screens are skipped. |
| <img src="docs/readme/moon-full.svg" width="22" align="top" alt=""> **Graphics** | <img src="docs/readme/bar-works.svg" width="90" alt=""><br>Works | psprecomp's software renderer at 480×272 with bilinear filtering. 78 scene pictures compared with PPSSPP's software renderer score 0.997 on average, title screens 1.000 ([research](docs/research.md), items 31, 36). |
| <img src="docs/readme/moon-full.svg" width="22" align="top" alt=""> **Music and sound effects** | <img src="docs/readme/bar-works.svg" width="90" alt=""><br>Works | Play in the window; headless runs can write them to a WAV file. |
| <img src="docs/readme/moon-full.svg" width="22" align="top" alt=""> **Movies** | <img src="docs/readme/bar-works.svg" width="90" alt=""><br>Works | Play when built with FFmpeg; skipped without it. |

The bring-up log and open issues are in [docs/research.md](docs/research.md). Its items are
referred to below by number.

<img src="docs/readme/stripes.svg" width="100%" alt="">

## Renderer

*Two ways to see Mikage-cho.* Beside psprecomp's faithful software renderer, a GPU renderer,
[BaiserPortableRenderer](https://github.com/vVKamiVv/BaiserPortableRenderer), is built as its own
project, so that other PSP recomps on psprecomp can use it too.

| Software renderer | GPU renderer |
|---|---|
| **The default, and the reference** | **Direct3D 12 or Vulkan, opt-in** |
| 480×272 with bilinear filtering, as on the PSP | Up to 8× the resolution with MSAA; 8× with 4× MSAA holds 60 frames a second (items 40, 43) |
| 78 scenes compared with PPSSPP score 0.997 on average; title screens 1.000 | Persona's title, hospital and a dungeon walk match the software renderer on every pixel (item 50) |
| Runs in a window, or headless for testing | Dithering off for smooth gradients; in-between frames above 60 Hz that follow the game's own camera in the dungeon (items 42, 49) |
| | Texture packs in PPSSPP's format (item 41); SDL3 window with gamepads |

The game's logic already aims at 60 updates a second (item 33); in heavier rooms, such as the
hospital field, it runs at 40, in the port as on the PSP (item 46). The rest of the PSP's GPU
features, for other games, are mostly done (item 50; three rare cases are drawn by the software a
primitive at a time); movie upscaling is planned. All of it is opt-in: on the launcher's Graphics
screen, or see [Running](#running).

<img src="docs/readme/stripes.svg" width="100%" alt="">

## Questions

**Is the game included?** No. You need your own PSP copy; only the port's own code is here and in
the releases.

**Can I play it start to finish?** Not yet. The opening chapters through SEBEC work; the rest of the
story has not been tried. Reports from further in are welcome.

**Why recompile instead of emulate?** The game's code runs as a native program, which leaves room
for higher resolutions, higher frame rates and PC features.

**Why does setup build the game on my PC?** The program is made from the game's own code, which
can't be shared. The launcher makes it from your copy, so nothing of the game is downloaded.

**Do my PPSSPP saves carry over?** Yes: point the launcher's Saves screen at PPSSPP's memory stick,
and they are imported the next time the game starts.

**Does it run on Linux, Steam Deck or Mac?** Linux builds from source and matches the Windows
pictures; its window and sound are still being tested, and the launcher is Windows only for now.
macOS isn't built yet.

**How can I help?** Play past SEBEC and [report](https://github.com/vVKamiVv/persona-psp-recomp/issues)
what breaks, with the area and what you were doing.

# Building from source

For working on the port. To play, use the launcher ([Play](#play)).

## Setup

1. Clone with the toolkit submodule:
   ```
   git clone --recurse-submodules <this repo>
   git config core.longpaths true
   ```
2. Dump your own UMD to an ISO and put it in the repo root as `Shin Megami Tensei - Persona.iso`.
3. Decrypt the executable with PPSSPP: Settings → System → Developer tools →
   "Dump decrypted EBOOT.BIN on game boot", boot the ISO once, then copy
   `PSP/SYSTEM/DUMP/ULUS10432_EBOOT.BIN` from PPSSPP's memstick folder into the repo root.
   It should start with `7F 45 4C 46` ("ELF").
4. Check it: `python -I tools/analyze_elf.py ULUS10432_EBOOT.BIN`

## Build

From a shell in the repo root (Windows, VS 2022 Build Tools):

```
cmake -S external/psprecomp -B build/psprecomp -G "Visual Studio 17 2022" -A x64
cmake --build build/psprecomp --config Release --target allegrexrecomp
mkdir generated
build/psprecomp/tools/allegrexrecomp/Release/allegrexrecomp.exe emit ULUS10432_EBOOT.BIN generated persona --base 0x08804000
build/psprecomp/tools/allegrexrecomp/Release/allegrexrecomp.exe relocate ULUS10432_EBOOT.BIN 0x08804000 extracted/EBOOT.reloc.prx
cmake -S . -B build/game -G "Visual Studio 17 2022" -A x64 -DFFMPEG_DIR=<ppsspp-ffmpeg>/Windows/x86_64
cmake --build build/game --config Release --target persona
```

- **Movies** need FFmpeg's H.264 decoder. `FFMPEG_DIR` points at a prebuilt FFmpeg with
  `include/` and `lib/`. PPSSPP's LGPL build works: `git clone https://github.com/hrydgard/ppsspp-ffmpeg`,
  then use its `Windows/x86_64`. Without `FFMPEG_DIR` the game still builds and skips movies.
- **SDL3 window and GPU renderer**: `-DPERSONA_BAISER_DIR=<checkout>` points at
  [BaiserPortableRenderer](https://github.com/vVKamiVv/BaiserPortableRenderer)
  (`git clone --recursive https://github.com/vVKamiVv/BaiserPortableRenderer.git`). The window then
  uses SDL3 for its picture, gamepads and audio, and the GPU renderer can be turned on. The window keeps
  the PSP's aspect and shows each new picture with vsync, so a variable-refresh display follows the
  game's frame rate. SDL3 is
  downloaded on the first configure, so that needs internet. If the SDL3 window or audio does not
  open, the Win32 window and waveOut are used. Give this build its own folder, e.g. `build/game-sdl`.
  Without it, the window needs Windows.
- **Linux** (tested on Ubuntu 24.04 with gcc 13 and Ninja): build `allegrexrecomp` and the game as
  above with `-G Ninja`, without `-A x64`, and with `-DPERSONA_BAISER_DIR`. SDL3 needs these
  packages: `libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxtst-dev
  libxfixes-dev libwayland-dev libxkbcommon-dev libdecor-0-dev libegl-dev libdrm-dev libgbm-dev
  libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev`. FFmpeg is optional, as on Windows.
  Headless pictures match the Windows build byte for byte. macOS is not built or tested.
- **Without the game**: with `generated/` empty (or `-DPERSONA_HOST_ONLY=ON`), CMake builds the port's
  own code (`persona_host`), `allegrexrecomp` and the tests, but not `persona`. CI
  ([.github/workflows/ci.yml](.github/workflows/ci.yml)) builds that way on Windows, Linux and macOS,
  and builds and tests the launcher on all three.

## Running

`persona.exe [image] [root] [seconds] [iso]`. With `seconds` = 0 the game opens a window and runs
until it is closed:

```
build/game-sdl/Release/persona.exe extracted/EBOOT.reloc.prx extracted 0
```

With `seconds` > 0 it runs headless for that much wall time, reading disc sectors straight from
the ISO, then prints a report and saves the screen to `build/last_frame.ppm`.

**Controls**: arrows = d-pad, Z = ✕, X = ○, A = □, S = △, Q/W = L/R, Enter = Start,
Backspace = Select, or an XInput controller. With the SDL3 window any gamepad SDL3 knows works,
mapped by position: south = ✕, east = ○, west = □, north = △, shoulders and triggers = L/R, Start
and Back = Start and Select, left stick = analog stick. F11 toggles borderless fullscreen,
Alt+Enter exclusive fullscreen at the desktop's mode, and F2 cycles the scaling: sharp bilinear
(the default: whole-pixel scaling, then smooth to fill the window), nearest, linear.

**Saves** go to `extracted/ms/PSP/SAVEDATA/` (one folder per slot, plain files). The system
screens the PSP itself would draw (the save/load slot list, Yes/No messages) appear as a panel
over the game; Z (pad A) confirms and X (pad B) goes back, as the game's own prompts say ✕ and ○.

Options, all off by default:
- `PERSONA_IMPORT_PPSSPP=<folder>` imports PPSSPP's saves the first time the game reads or writes
  a save. The folder is PPSSPP's memory stick or its `PSP/SAVEDATA`. PPSSPP keeps Persona's saves
  encrypted; the port decrypts them into its own folder and leaves saves it already has
  untouched (item 48).
- `PERSONA_PSP_SPEED=1` makes each frame take as many vblanks as its CPU and GPU work would take
  on a PSP, so the game slows down where the PSP did (item 46).
- `PERSONA_AUDIO_WAV=build/audio.wav` writes the game's sound to a WAV file instead of the
  speakers, headless runs included.

### GPU renderer

In the `PERSONA_BAISER_DIR` build:
- `PERSONA_RENDERER=baiser` draws the game on the GPU (Direct3D 12 or Vulkan). Without it, or
  when no GPU is found (`persona: no GPU backend, drawing in software`), the software renderer
  draws as before. VRAM, which the game's CPU and the screenshots read, gets the GPU's picture
  when it is read (item 44).
- `PERSONA_SCALE=<1-8>` draws at that many times 480×272 (default 1). `0` picks the smallest
  whole multiple that covers the display's height (8 on a 2160-pixel-high display).
- `PERSONA_MSAA=<2|4|8>` turns on multisample anti-aliasing, reduced to what the GPU supports.
- `PERSONA_FULL_COLOUR=1` leaves out the PSP's dithering, so gradients are smooth.
- `PERSONA_SMOOTH=1` draws frames in between the game's, so a display faster than the game's
  frame rate gets a new picture at every refresh (items 42, 43, 49). In the dungeon, walks, side
  steps, turns and stairs follow the game's own camera; elsewhere the picture is blended between
  the last two frames, one frame late.
- `PERSONA_TEXTURES=<folder>` loads a texture pack made for PPSSPP for this game, unchanged
  (item 41): `textures.ini` or `textures.zip`, its `[games]` entry for ULUS10432, PNG, DDS, KTX2
  and ZIM images and mip levels. An HD UI pack draws correctly at 2×. The software renderer
  ignores packs.
  The default is `extracted/ms/PSP/TEXTURES/ULUS10432`, where PPSSPP keeps it on its memory
  stick. Movie frames are left alone unless the pack asks; above 1× they get a bicubic filter.
  `PERSONA_TEXTURE_DUMP=<folder>` saves each texture the game uses as a PNG under its pack name,
  the same names as in PPSSPP's own dumps.
- `BPR_SOFTWARE=1` also has the software renderer draw into VRAM, which costs most of a frame's
  CPU time. `BPR_CHECK=1` turns that on and compares the two pictures every frame;
  `BPR_CHECK_DIR=<dir>` saves frames that differ as PPM pairs (item 39). The headless report
  then ends with a `bpr:` line.

The save/load panel, which the port draws into VRAM itself, stays at the PSP's detail.

## Testing

`ctest --test-dir build/game -C Release` runs the host-code tests. In the `PERSONA_BAISER_DIR`
build, `test_bpr_features` also draws graphics features Persona's scenes don't use, on the GPU
and in software, and compares the pictures in four runs: `bpr_features`, `bpr_features_written`
(the GPU alone, its VRAM read back), `bpr_features_2x` and `bpr_features_msaa`. They are skipped
without a GPU; `BPR_LOW_POWER=1` runs them on the low-power GPU where there are two.

### Scripted runs

Headless runs repeat exactly: the game's clocks follow emulated time from a fixed date and the
threads run in a fixed order, so the same script lands on the same frames every time
(items 23, 24). Only how far a run gets in its `seconds` depends on the host's speed. Frame
numbers count calls of `sceDisplaySetFrameBuf`, and times are that count / 59.94. The game
usually makes two calls a frame (item 33), so a script second is about half a second of game
time.

- `PERSONA_INPUT="35:start,44:cross,50:left/2"` presses buttons at those seconds for 0.15 s
  (`/2` holds for 2 seconds), saving the screen before each press as `build/shot_NN.ppm`. In
  first person, tap turns with `/0.1`: a 0.15 s press can turn twice. Buttons joined with `+` are
  held together, e.g. `up+left/0.2`.
- `PERSONA_LIVE=build/live.txt` steers a running game from a file that must exist at start and is
  read again every frame, so lines can be appended while it runs. It works in the window too, at
  real speed, its presses replacing the keyboard's. Entries run one after another, after the last
  `PERSONA_INPUT` press; each line ends in a newline:
  - a press (`cross`, `left/2`, `up+left/0.2`), `wait 1.5`, `shot` (saves `build/live_NNN.ppm`,
    or in `PERSONA_LIVE_SHOTS=<dir>`) or `quit`;
  - `settle [FRAMES] [MAX]` holds back the lines after it until FRAMES presented frames in a row
    (default 30) show the same picture, not of one colour and not nearly black;
    `until ADDR VALUE [SIZE] [MAX]` until memory holds VALUE. Both give up after MAX seconds
    (default 30) and log `persona: live settled`, `reached` or `timeout`. `ignore X Y W H` leaves
    a box out of later settles (`ignore 448 0 32 32` for the HUD's turning moon); `ignore` alone
    takes it back;
  - `peek ADDR [LEN]` (`peek *PTR+OFF [LEN]` reads at an offset from the address stored at PTR,
    and is logged empty while that is null),
    `poke ADDR VALUE [SIZE]`, `hold ADDR VALUE [SIZE]` (written again every frame until
    `unhold ADDR`; `*PTR+OFF` works here too), `watch ADDR` (logs the next 8 writes and the calls
    in flight), `watchread ADDR` (names each reading function, `-DPERSONA_TRACE=ON` builds only)
    and `dump PATH` (the 32 MB of RAM).

  Each entry but `shot` and `quit` is logged as `persona: live <seconds>:<entry>`; a line
  starting `@<seconds> ` runs at that game time, so the logged lines replay a session exactly.
  While 256 shots and memory entries wait, the file is not read further.
- `PERSONA_SAVE_ROOT=<dir>` keeps a run's saves in `<dir>/ms/PSP/SAVEDATA` instead of `extracted/ms`.
- `PERSONA_FRAMES=3560-3700` saves each of those frames as `fNNNNNN.ppm` in `PERSONA_FRAMES_DIR`
  (default `build/frames`, which must exist). `PERSONA_SHOT_EVERY=2` saves one every 2 seconds as
  `build/auto_NNN.ppm`.

`python -I tools/live.py` wraps these. `start --save <folder of saves> [--replay FILE]` runs the
game in the background with a copy of those saves (`--seconds 0` for the window; it refuses while
another run still holds `build/live.log`), `send ENTRY...`
waits for the shots and peeks, `walk FACING MOVES` steps through first-person dungeons, `state`
reads the party's HP and SP, the money and the dungeon cell and facing, `map` draws the dungeon
floor, `heal` fills HP and SP, `noencounters` and `encounters` switch random battles off and on,
and `replay LOG OUT` turns a run's log into a `--replay` file. The addresses it uses are in
docs/research.md.

### Debugging

- `PERSONA_TRACE_FRAMES=3595-3596` logs every GPU command and primitive drawn after those frames.
- `PSPRECOMP_VRAM_LOG=1` logs how the game uses VRAM: each new draw target, depth buffer, texture
  or CLUT read from VRAM, displayed buffer and movie destination, and the CPU's VRAM reads and
  writes per flip, each once, with the flip number.
- `PERSONA_FRAME_LOG=1` (`-DPERSONA_TRACE=ON` builds only) logs each distinct caller of the game's
  frame step (0x08804EF0, module base 0x08804000 + 0xEF0) and of `sceDisplaySetFrameBuf` (item 33).
- A headless run that presents no frame for 30 s prints the last loop branch, the recent function
  trace and the threads, then exits with code 4. The branch and trace are only recorded with
  `-DPERSONA_TRACE=ON`, which is slower; give that build its own folder, e.g. `build/game-trace`.
- `tools/ppm2png.py` converts captures to PNG, `tools/contact_sheet.py` tiles many into one,
  `tools/odd_frames.py` lists pictures that differ from both neighbours (one-frame glitches), and
  `tools/host_threads.py <pid>` samples where each thread of a running game is.

### Comparing with PPSSPP

The same script can be played in PPSSPP and the pictures compared. Set PPSSPP up first:

1. Make a private copy of a PPSSPP Windows build: `PPSSPPWindows64.exe` and its `assets/` in a
   folder of their own (e.g. `build/ppsspp_gui`). Give it a `memstick/PSP/SYSTEM/ppsspp.ini` with
   `RemoteDebuggerOnStartup = True` and `RemoteISOPort = 45678` under `[General]`, and
   `SoftwareRenderer = True`, `InternalResolution = 1` and `GraphicsBackend = 2 (DIRECT3D11)`
   under `[Graphics]`. PPSSPP's headless build can't serve its debugger on Windows. While its
   debugger runs, PPSSPP reports the PC's local address and port to report.ppsspp.org.
2. `python -I tools/save_to_ppsspp.py extracted/ms/PSP/SAVEDATA build/ppsspp_gui/memstick/PSP/SAVEDATA`
   copies the port's saves there; PPSSPP reads them as unencrypted saves.

Then:

    python -I tools/scene_compare.py <scene>.txt... [--out build/compare] [--side port|ppsspp|both|none]

A scene file lists `save <folder>` lines (the run's only saves), then `PERSONA_LIVE` entries played
on both sides, `port: ENTRY` or `ppsspp: ENTRY` lines for one side only (the PSP's own save dialogs
differ), and `shot NAME` for a picture. After each picture the party's HP and SP, the money and the
dungeon cell and facing are read on both sides. A script that settles before each press and picture
lands on the same scene in both, however long loading takes. It writes `build/compare/<scene>/`
with both pictures and their difference as `NAME_<score>.png`, and `build/compare/report.txt`
with each score, the mean absolute difference per channel (`mad`) and any state that differs. It
replaces PPSSPP's `memstick/PSP/SAVEDATA` for each scene; the first run moves the folder there to
`SAVEDATA.orig`.

Up to the first load, frames can also be compared by number:
`python -I tools/ppsspp_capture.py build/ppsspp_gui/PPSSPPWindows64.exe <iso> --input "..." --frames a-b --out build/ref`
plays `--input` (the `PERSONA_INPUT` syntax) and saves frames numbered like `PERSONA_FRAMES`
(`--every N` for every Nth); its window opens minimised. `python -I tools/compare_frames.py build/frames build/ref --pairs build/pairs`
then scores each frame as the share of pixels within 32/255 and saves the worst pairs side by side,
port on the left; `--search N` looks for the best match within ±N frames, since loading takes a
different number of frames in each.

## Requirements

- Windows, Visual Studio 2022 Build Tools (C++ workload), CMake, Python 3.
- Or Linux with gcc, CMake, Ninja and Python 3, built with `PERSONA_BAISER_DIR`.
- For the launcher: Rust and the Tauri CLI (`cargo install tauri-cli --version "^2"`).

## The launcher and releases

The launcher ([launcher/](launcher)) is a Tauri app. `cargo build --release --features release` in
`launcher/` builds it; `cargo test --release` runs its tests. It sets the game up with the setup kit in
`setup\` beside it: zig, the recompiler, psprecomp's headers, the port's own code compiled with zig,
and `build.json` with the compile and link command lines. The kit is made by
`launcher/scripts/setup-kit.ps1 -BuildDir <build> -Zig <zig folder> -OutDir <new folder>` from a zig
build of the port with the GPU renderer and an FFmpeg from `build-ffmpeg.sh` (below):

```
cmake -S . -B build/game-zig -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=cmake/zig-toolchain.cmake -DZIG=<zig.exe> -DFFMPEG_DIR=<ffmpeg> -DPERSONA_BAISER_DIR=<checkout>
cmake --build build/game-zig --target persona allegrexrecomp
```

The `ZIG` environment variable can name `zig.exe` instead of `-DZIG`. The toolchain file writes small
`zig-ar`, `zig-ranlib` and `zig-rc` wrappers into the build folder.

A release is made on Windows with Git Bash, Ninja, mingw32-make and zig 0.17.1, with the C emitted
from your EBOOT in `generated/` ([Build](#build)): the game is linked once to prove the kit links, but
its code is not shipped.
1. `launcher/scripts/build-ffmpeg.sh ffmpeg-4.4.5.tar.xz <zig folder> build/tools/ffmpeg-zig-release`
   builds the FFmpeg the game links (the H.264 decoder only, static) from FFmpeg's source. Check the
   tarball against FFmpeg's signature first; the script doesn't.
2. `launcher/scripts/release.ps1 -OutDir build/release -BaiserDir <BaiserPortableRenderer checkout>`
   builds the port with zig in `build/release-zig`, the setup kit, the portable launcher and
   `Persona-Setup.exe` (the launcher with the kit inside), checks that none of them holds a path or
   user name of the PC they were built on, signs the Setup for the updater and writes `latest.json`
   with the version's section of [CHANGELOG.md](CHANGELOG.md) as its notes. It then packs
   `Persona-<version>-windows-x64.zip` (the launcher, `setup\`, `recomplauncher.json`, LICENSE and
   THIRD-PARTY.txt) and writes `SHA256SUMS.txt`. The version comes from `launcher/Cargo.toml`, and
   `-OutDir` must be a new folder. zig is taken from `build/tools/zig-x86_64-windows-0.17.1` and
   FFmpeg from `build/tools/ffmpeg-zig-release` unless `-Zig` or `-FFmpeg` name others. The
   updater's key is `updater.key` and `updater.key.password` in `-KeyDir`, by default
   `%USERPROFILE%\.persona-psp-recomp`.
3. Upload `Persona-Setup.exe`, its `.sig`, `latest.json`, the zip and `SHA256SUMS.txt` to the GitHub
   release `v<version>`. Installed launchers find it through `releases/latest/download/latest.json`.

## License

The code in this repository is MIT-licensed; see [LICENSE](LICENSE). What the releases carry from
others, and under which licences, is in [launcher/THIRD-PARTY.txt](launcher/THIRD-PARTY.txt). The license does not cover the
game, its data, or any code generated from it. Those remain the property of their owners.
psprecomp (in `external/psprecomp`) is MIT-licensed under its own notice.

A fan project, not affiliated with or endorsed by Atlus or SEGA. *Shin Megami Tensei: Persona* is
their trademark. No game data is distributed here.
