# Persona PSP recomp

A static recompilation of *Shin Megami Tensei: Persona* (PSP, ULUS-10432) to a native Windows
executable, which also builds on Linux. It is built on
[psprecomp](https://github.com/sp00nznet/psprecomp). The submodule tracks a fork
([vVKamiVv/psprecomp](https://github.com/vVKamiVv/psprecomp), branch `persona`) that carries the
psprecomp fixes found with this game. Those fixes are offered upstream in
[sp00nznet/psprecomp#43](https://github.com/sp00nznet/psprecomp/pull/43) to
[#46](https://github.com/sp00nznet/psprecomp/pull/46).

> **Work in progress.** This is not a playable release yet. The game has been played from a new
> game through SEBEC into the other world's St. Hermelin, but the rest of the story has not been tried, and there is no installer
> or release. See [Status](#status). A GPU renderer for higher resolutions and frame rates is in
> development beside it; see [Renderer](#renderer-in-development).

**No game data is in this repository.** You need your own dump of the game. There is no ISO,
EBOOT, asset, decryption key or C generated from the game's code here: you generate the code
locally from your own copy.

## Status

| Area | State |
|---|---|
| Boot, title screen, menus | Run in a window and headless |
| Story | Played from a new game through St. Hermelin, Mikage Hospital, the city map, the Underground Passage and SEBEC to its boss, then into the other world's St. Hermelin, with their battles, menus and saves; the Velvet Room has been tested (item 51) |
| The rest of the game | Not yet tested |
| Saves | Saving at the Agastya Tree, loading and Suspend/CONTINUE work; saves are plain files in `extracted/ms/PSP/SAVEDATA/` |
| PPSSPP saves | Imported on request with `PERSONA_IMPORT_PPSSPP` (see [Running](#running)) |
| System dialogs | The save/load slot list and Yes/No messages are drawn as a panel over the game in a built-in pixel font (ASCII only; other characters show as `?`); the firmware's "Saving…" screens are skipped |
| Graphics | psprecomp's software renderer at 480×272 with bilinear filtering. 78 scene pictures compared with PPSSPP's software renderer score 0.997 on average, title screens 1.000 ([research](docs/research.md), items 31, 36) |
| Music and sound effects | Play in the window; headless runs can write them to a WAV file |
| Movies | Play when built with FFmpeg; skipped without it |

The bring-up log and open issues are in [docs/research.md](docs/research.md). Its items are
referred to below by number.

## Renderer (in development)

A GPU renderer, [BaiserPortableRenderer](https://github.com/vVKamiVv/BaiserPortableRenderer), is
built as its own project, so that other PSP recomps on psprecomp can use it too. It aims at a
picture and frame rate beyond the PSP's 480×272. The game's logic already aims at 60 updates a
second (item 33); in heavier rooms, such as the hospital field, it runs at 40, in the port as on
the PSP (item 46).

| Step | State |
|---|---|
| SDL3 window, gamepads and audio | Done on Windows. Linux builds; its window and sound are not yet tested |
| GPU drawing (Direct3D 12 or Vulkan) | Done. Persona's title, hospital and a dungeon walk match the software renderer on every pixel (item 50) |
| Higher resolutions (up to 8×), MSAA, no dithering | Done (item 40); 8× with 4× MSAA holds 60 frames a second in the window (item 43) |
| Texture packs in PPSSPP's format | Done (item 41) |
| Frames in between for displays above 60 Hz | Done; in the dungeon, walks, turns and stairs follow the game's own camera with no delay (items 42, 49) |
| The rest of the PSP's GPU features, for other games | Mostly done (item 50); three rare cases are drawn by the software a primitive at a time |
| Movie upscaling | Planned |

All of it is opt-in (see [Running](#running)). The software renderer stays the default and the
reference.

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

## License

The code in this repository is MIT-licensed; see [LICENSE](LICENSE). The license does not cover the
game, its data, or any code generated from it. Those remain the property of their owners.
psprecomp (in `external/psprecomp`) is MIT-licensed under its own notice.
