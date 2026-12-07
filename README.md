# Persona PSP recomp

A static recompilation of *Shin Megami Tensei: Persona* (PSP, ULUS-10432) to a native Windows
executable (it also builds on Linux), built on [psprecomp](https://github.com/sp00nznet/psprecomp). The submodule tracks
a fork ([vVKamiVv/psprecomp](https://github.com/vVKamiVv/psprecomp), branch `persona`), which
carries psprecomp fixes found with this game.

> **Work in progress.** This is not a playable port yet. A new game runs through the opening into
> the school, and the first battle runs from a save, but most of the game has not been tried, and
> there is no installer or release. See [Status](#status). A GPU renderer for higher resolutions
> and frame rates is in development beside it; see [Renderer](#renderer-in-development).

**No game data is in this repository.** You need your own dump of the game. There is no ISO,
EBOOT, asset, decryption key or C generated from the game's code here: you generate the code
locally from your own copy.

## Status

| Area | State |
|---|---|
| Boot, title screen, menus | Run, in a window and headless |
| New game | Plays through the opening into the school: free roam and the first-person corridor |
| Mikage Hospital to the first battle | Runs headless from a suspend save: the hospital, a movie and the first, scripted battle |
| The rest of the game | Not yet tested |
| Saves | Saving at the Agastya Tree, loading and Suspend/CONTINUE work; saves are plain files in `extracted/ms/PSP/SAVEDATA/` |
| System dialogs | The save/load slot list and Yes/No messages are drawn as a panel over the game, in a built-in pixel font (ASCII only; other characters show as `?`); the firmware's "Saving…" screens are skipped |
| Graphics | psprecomp's software renderer at 480×272, with bilinear filtering; first-battle frames score 0.999–1.000 against the same frames in PPSSPP's software renderer ([research](docs/research.md), items 21–22). An optional GPU renderer (Direct3D 12 or Vulkan, also 480×272) matches the software one to a mean difference of about 0.01 (item 39); see [Renderer](#renderer-in-development) |
| Music and sound effects | Play in window mode; headless runs can write them to a WAV file |
| Movies | Play when built with FFmpeg; skipped without it |
| PPSSPP saves | Imported on request with `PERSONA_IMPORT_PPSSPP` (see [Build](#build)); an imported save loads |

The bring-up log and open issues are in [docs/research.md](docs/research.md).

## Renderer (in development)

A GPU renderer, [BaiserPortableRenderer](https://github.com/vVKamiVv/BaiserPortableRenderer), is being built as its own
project, so that other PSP recomps on psprecomp can use it too. The aim is
a picture and frame rate beyond the PSP's 480×272. The game's logic already aims at 60 updates
a second (item 33); in heavier rooms, such as the hospital field, it runs at 40, in the port as on
the PSP (item 46).

| Step | State |
|---|---|
| SDL3 window, gamepads and audio | Done; sound and a gamepad work on Windows. Linux builds, its window is not yet tested |
| GPU drawing at 480×272 (Direct3D 12 or Vulkan) | Done; matches the software renderer to a mean difference of about 0.01 (item 39) |
| Higher resolutions (up to 8×), MSAA, no dithering | Done (item 40) |
| Texture packs in PPSSPP's format | Done, PNG images only (item 41) |
| Frames in between for displays above 60 Hz | Done; in the dungeon, walks, turns and stairs follow the game's own camera with no delay (items 42, 49) |
| Movie upscaling, the rest of the PSP's GPU features for other games | Planned |

All of it is opt-in (the variables are under [Build](#build)). So far it has been checked headless,
frame by frame against the software renderer and the game's own frames, but not yet in the
window, and its speed is not yet measured. The software renderer stays the default and the
reference.

## License

The code in this repository is MIT-licensed; see [LICENSE](LICENSE). The license does not cover the game, its
data, or any code generated from it. Those remain the property of their owners.
psprecomp (in `external/psprecomp`) is MIT-licensed under its own notice.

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
build/game/Release/persona.exe extracted/EBOOT.reloc.prx extracted 30
```

Movies need FFmpeg's H.264 decoder. `FFMPEG_DIR` points at a prebuilt FFmpeg with `include/` and
`lib/`. PPSSPP's LGPL build works: `git clone https://github.com/hrydgard/ppsspp-ffmpeg`, then use
its `Windows/x86_64`. Without `FFMPEG_DIR` the game still builds, and movies are skipped.

`PERSONA_BAISER_DIR` (optional) points at a checkout of
[BaiserPortableRenderer](https://github.com/vVKamiVv/BaiserPortableRenderer) (`git clone --recursive https://github.com/vVKamiVv/BaiserPortableRenderer.git`). With it, window mode uses an SDL3 window, SDL3 gamepads and SDL3 audio. The window
draws through SDL's GPU API (Direct3D 12 or Vulkan), scaled with the PSP's aspect. It shows each
new picture as the game presents it, with vsync, so a variable-refresh display follows the game's
frame rate. SDL3 is downloaded on the first configure, so that needs internet. If
the SDL3 window or audio does not open, the Win32 window and waveOut are used. Without
`PERSONA_BAISER_DIR` nothing changes, and a window needs Windows. Give this build its own folder,
e.g. `build/game-sdl`.

In that build, `PERSONA_RENDERER=baiser` draws the game on the GPU (Direct3D 12 or Vulkan, by default at
480×272). VRAM, which the game's CPU and the screenshots read, gets the GPU's picture when they read it
(docs/research.md, item 44); `BPR_SOFTWARE=1` has the software renderer draw into VRAM beside it as well,
which costs most of a frame's CPU time. Without the variable, or when no GPU is found (`persona: no GPU backend, drawing
in software`), the software renderer draws as before. `BPR_CHECK=1` turns that on and compares the two
pictures every frame, logging the difference; `BPR_CHECK_DIR=<dir>` saves frames that differ as PPM pairs
(docs/research.md, item 39). The headless report then ends with a `bpr:` line.

With the GPU renderer, three more variables draw beyond the PSP's picture (docs/research.md, item 40; 8x with
4x MSAA keeps 60 frames a second in the window, item 43):
- `PERSONA_SCALE=<1-8>` draws at that many times 480×272 (default 1). `0` picks the smallest
  whole multiple that covers the display's height (8 on a 2160-pixel-high display).
- `PERSONA_MSAA=<2|4|8>` turns on multisample anti-aliasing, reduced to what the GPU supports.
  Default off.
- `PERSONA_FULL_COLOUR=1` leaves out the PSP's dithering, so gradients are smooth.

The GPU renderer also loads texture packs made for PPSSPP for this game, unchanged (docs/research.md, item 41):
PNG, DDS, KTX2 and ZIM images, mip levels, `textures.zip` and the `[games]` entry for ULUS10432. An HD UI
pack draws correctly at 2x, and textures get the same names as in PPSSPP's own dumps. Movie frames are left alone unless the pack asks, and above 1x they are drawn
with a bicubic filter. The software renderer ignores packs:
- `PERSONA_TEXTURES=<folder>` is the pack: `textures.ini` (or `textures.zip`) and images. Default
  `<root>/ms/PSP/TEXTURES/ULUS10432` (`<root>` as below, so `extracted/...`), where PPSSPP keeps it on
  its memory stick.
- `PERSONA_TEXTURE_DUMP=<folder>` saves each texture the game uses as a PNG under its pack name, for
  making packs.

`PERSONA_SMOOTH=1` (GPU renderer only) draws frames in between the game's, so a display faster than
the game's frame rate gets a new picture at every refresh (docs/research.md, item 42). In the dungeon,
walks, side steps, turns and stairs follow the game's own camera with no delay; elsewhere the picture is
blended between the last two frames, one frame late. On a 144 Hz display it presents at every refresh
(docs/research.md, item 43).

The save/load dialog panel, which the port draws into VRAM itself, stays at the PSP's detail.

Linux (tested on Ubuntu 24.04 with gcc 13 and Ninja, headless runs only; the window and sound
are not yet tested there): build `allegrexrecomp` and the game as above with `-G Ninja` and without
`-A x64`, and pass `-DPERSONA_BAISER_DIR=<BaiserPortableRenderer checkout>`. SDL3 needs these
packages: `libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxtst-dev
libxfixes-dev libwayland-dev libxkbcommon-dev libdecor-0-dev libegl-dev libdrm-dev libgbm-dev
libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev`. FFmpeg is optional, as on Windows.
Headless pictures match the Windows build byte for byte. macOS is not built or tested.

`persona.exe [image] [root] [seconds] [iso]` runs the game headless for `seconds`, reading disc
sectors straight from the ISO, then prints a report and saves the screen to `build/last_frame.ppm`.
With `seconds` = 0 it opens a window instead and runs until you close it:

```
build/game/Release/persona.exe extracted/EBOOT.reloc.prx extracted 0
```

- `PERSONA_PSP_SPEED=1` makes each frame take as many vblanks as its CPU and GPU work would take
  on a PSP, so the game slows down where the PSP did (docs/research.md, item 46). Off by default:
  a steady pace.
- `PERSONA_IMPORT_PPSSPP=<folder>` imports PPSSPP's saves the first time the game reads or writes
  a save: the folder is PPSSPP's memory stick or its `PSP/SAVEDATA` folder. PPSSPP keeps
  Persona's saves encrypted; the port decrypts them into its own folder (docs/research.md,
  item 48). Saves the port already has are left untouched.

Tests (host code only): `ctest --test-dir build/game -C Release`. With `PERSONA_BAISER_DIR`,
`test_bpr_features` also draws graphics features Persona's scenes don't use on the GPU and in software
and compares the pictures, in four runs: `bpr_features`, `bpr_features_written` (the GPU alone,
its VRAM read back), `bpr_features_2x` and `bpr_features_msaa` (skipped without a GPU).
`BPR_LOW_POWER=1` runs them on the low-power GPU where there are two.

Controls: arrows = d-pad, Z = ✕, X = ○, A = □, S = △, Q/W = L/R, Enter = Start,
Backspace = Select, or an XInput controller.

With the SDL3 window (`PERSONA_BAISER_DIR`), any gamepad SDL3 knows works. Its buttons are mapped
by position: south = ✕, east = ○, west = □, north = △, shoulders and triggers = L/R, Start and
Back = Start and Select, left stick = analog stick. F11 turns borderless fullscreen on and off,
Alt+Enter exclusive fullscreen (at the desktop's mode). F2 cycles the scaling: sharp bilinear (the
default: whole-pixel scaling, then smooth to fill the window), nearest, linear.

Headless runs can be scripted and captured frame by frame. Frame numbers count calls of
`sceDisplaySetFrameBuf` and times are that count / 59.94. The game usually makes two calls per
frame (docs/research.md, item 33), so a script second is about half a second of game time. The
game's clocks follow emulated time from a
fixed date. Headless runs repeat: the same script lands on the same frames every time
(docs/research.md, item 24). The `seconds` argument is still wall time, so only how far a run
gets depends on the host's speed:

- `PERSONA_INPUT="35:start,44:cross,50:left/2"` presses buttons at those seconds for 0.15 s
  (`/2` holds for 2 seconds, e.g. to walk), saving the screen before each press as
  `build/shot_NN.ppm`. In first person, tap turns with `/0.1`: a 0.15 s press can turn twice.
  Buttons joined with `+` are held together, e.g. `up+left/0.2` for a diagonal.
- `PERSONA_LIVE=build/live.txt` steers a running game from a file, which must exist at start and
  is read again every frame, so lines can be appended while it runs. Each line ends in a newline
  and is a press (`cross`, `left/2`, `up+left/0.2`), `wait 1.5`, `shot` (saves
  `build/live_NNN.ppm`) or `quit`. Entries run one after another, after the last
  `PERSONA_INPUT` press. `settle [FRAMES] [MAX]` holds back the lines after it until FRAMES
  presented frames in a row (default 30) show the same picture, not of one colour and not nearly
  black; `until ADDR VALUE [SIZE] [MAX]` until memory holds VALUE. Both give up after MAX seconds
  (default 30) and log `persona: live settled`, `reached` or `timeout`. `ignore X Y W H` leaves a
  box out of later settles (`ignore 448 0 32 32` for the HUD's turning moon); `ignore` alone takes
  it back. `PERSONA_LIVE_SHOTS=<dir>` saves the shots there instead of `build`. It also works in
  window mode, for tests at real speed; its presses then replace the keyboard's.
  Memory entries run in turn too: `peek ADDR [LEN]` (`peek *PTR+OFF [LEN]` reads at an offset
  from the address stored at PTR, and is logged empty while that is null), `poke ADDR VALUE [SIZE]`,
  `hold ADDR VALUE [SIZE]` (written again every frame until `unhold ADDR`; `*PTR+OFF` holds at an
  offset from the address stored at PTR), `watch ADDR` (logs the next 8 writes and the calls in
  flight), `watchread ADDR` (names each reading function, in a `-DPERSONA_TRACE=ON` build only)
  and `dump PATH` (the 32 MB of RAM). Each entry but `shot` and `quit`
  is logged as `persona: live <seconds>:<entry>`; a line starting `@<seconds> ` runs at that
  game time, so the logged lines replay a session exactly. While 256 shots and memory entries
  wait, the file is not read further until one has run.
- `PERSONA_SAVE_ROOT=<dir>` keeps a run's saves in `<dir>/ms/PSP/SAVEDATA` instead of `extracted/ms`.
- `python -I tools/live.py` wraps both: `start --save <folder of saves> [--replay FILE]` runs the
  game in the background with a copy of those saves (it refuses while another run still holds
  `build/live.log`), `send ENTRY...` waits for the shots and
  peeks, `walk FACING MOVES` steps through first-person dungeons, `state` reads the party's HP
  and SP, the money and, in a dungeon, the party's cell and facing, `map` draws the dungeon
  floor (walls, explored cells, switches, stairs and doors), `heal` fills HP and SP, `noencounters` stops random battles (`encounters` allows them again), and
  `replay LOG OUT` turns a run's log into a `--replay` file (which also suits scripts too long
  for `PERSONA_INPUT`). The addresses it uses are in docs/research.md.
- `PERSONA_FRAMES=3560-3700` saves each of those frames as `fNNNNNN.ppm` in `PERSONA_FRAMES_DIR`
  (default `build/frames`, which must exist). `PERSONA_SHOT_EVERY=2` saves one every 2 seconds
  as `build/auto_NNN.ppm`.
- `PERSONA_TRACE_FRAMES=3595-3596` logs to stderr every GPU command and primitive drawn after
  each of those frames, which make the next frame (here 3596-3597).
- `PSPRECOMP_VRAM_LOG=1` logs to stderr how the game uses VRAM: each new draw target, depth
  buffer, texture or CLUT read from VRAM, displayed buffer and movie destination, and, per flip,
  the game's CPU reads and writes of VRAM. Each is logged once, with the flip number.
- `PERSONA_FRAME_LOG=1` (a `-DPERSONA_TRACE=ON` build only) logs each distinct caller of the
  game's frame step (0x08804EF0, module base 0x08804000 + 0xEF0) and of `sceDisplaySetFrameBuf`
  (docs/research.md, item 33).

A headless run that presents no frame for 30 s (wall time) prints the last loop
branch, the recent function trace and the threads, then exits with code 4. The loop branch and
trace are only recorded in a build with `-DPERSONA_TRACE=ON`, which is slower; give it its own
build folder, e.g. `cmake -S . -B build/game-trace ... -DPERSONA_TRACE=ON`.

`tools/ppm2png.py` converts captures to PNG, `tools/contact_sheet.py` tiles many into one, and
`tools/odd_frames.py` lists pictures that differ from both neighbours (one-frame glitches).
`tools/host_threads.py <pid>` samples where each thread of a running game is, for a hang.

### Comparing with PPSSPP

The same script can be played in PPSSPP, and the pictures compared. Set PPSSPP up first (step 1
below), then:

    python -I tools/scene_compare.py <scene>.txt... [--out build/compare] [--side port|ppsspp|both|none]

A scene file lists `save <folder>` lines (the run's only saves), then `PERSONA_LIVE` entries
played on both sides, `port: ENTRY` or `ppsspp: ENTRY` lines for one side only (the PSP's own save
dialogs differ), and `shot NAME` for a picture. After each picture the party's HP and SP, the money
and the dungeon cell and facing are read on both sides. A script that settles before each press and
picture lands on the same scene in both, however long loading takes. It writes
`build/compare/<scene>/` with both pictures and their difference as `NAME_<score>.png`, and
`build/compare/report.txt` with each score, the mean absolute difference per channel (`mad`)
and any state that differs. It replaces PPSSPP's
`memstick/PSP/SAVEDATA` for each scene; the first run moves the folder there to `SAVEDATA.orig`.

The older method compares by frame number. It works up to the first load; past that, use
`scene_compare.py`:

1. Make a private copy of a PPSSPP Windows build: `PPSSPPWindows64.exe` plus its `assets/`,
   in a folder of its own (e.g. `build/ppsspp_gui`). Give it a
   `memstick/PSP/SYSTEM/ppsspp.ini` with `RemoteDebuggerOnStartup = True` and
   `RemoteISOPort = 45678` under `[General]`, and `SoftwareRenderer = True`,
   `InternalResolution = 1` and `GraphicsBackend = 2 (DIRECT3D11)` under `[Graphics]`.
   PPSSPP's headless build can't serve its debugger on Windows. While its debugger runs,
   PPSSPP reports the PC's local address and port to report.ppsspp.org.
2. `python -I tools/save_to_ppsspp.py extracted/ms/PSP/SAVEDATA build/ppsspp_gui/memstick/PSP/SAVEDATA`
   copies the port's saves there. PPSSPP reads them as unencrypted saves.
3. `python -I tools/ppsspp_capture.py build/ppsspp_gui/PPSSPPWindows64.exe <iso> --input "..." --frames a-b --out build/ref`
   plays `--input` (the `PERSONA_INPUT` syntax) and saves frames numbered like `PERSONA_FRAMES`.
   `--every N` saves every Nth frame. The window opens minimised.
4. `python -I tools/compare_frames.py build/frames build/ref --pairs build/pairs` scores each
   frame: the share of pixels within 32/255. It saves the worst pairs side by side, port on the left.
   Loading takes a different number of frames in each, so `--search` looks for the best match
   within ±N frames.

`PERSONA_AUDIO_WAV=build/audio.wav` writes the game's sound to a WAV file instead of the
speakers, including in headless runs.

Saves go to `extracted/ms/PSP/SAVEDATA/` (one folder per slot, plain files). The system
screens the PSP itself would draw (the save/load slot list, Yes/No messages) appear as a panel
over the game; Z (pad A) confirms and X (pad B) goes back, as the game's own prompts say ✕ and ○.

## Requirements

- Windows, Visual Studio 2022 Build Tools (C++ workload), CMake, Python 3.
- Or Linux with gcc, CMake, Ninja and Python 3, built with `PERSONA_BAISER_DIR` (see Build).
