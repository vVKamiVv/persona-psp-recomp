# Running, testing and debugging

For a build made as in [building.md](building.md). The numbered items are in [research.md](research.md).

## Running

`persona.exe [image] [root] [seconds] [iso]`. With `seconds` = 0 the game opens a window and runs
until it is closed:

```
build/game-sdl/Release/persona.exe extracted/EBOOT.reloc.prx extracted 0
```

With `seconds` > 0 it runs headless for that much wall time, reading disc sectors straight from
the ISO, then prints a report and saves the screen to `build/last_frame.ppm`.

The game reads its data as raw sectors (`disc0:/sce_lbn...`), which come from the ISO. A modded EBOOT may
instead open a disc file by name (`disc0:/PSP_GAME/USRDIR/datapack.bin`); the port looks that name up in
the ISO's directories and serves the file from the ISO too (src/mods_persona.c `persona_mods_disc_file`). So when you
run a game built with an EBOOT or disc mod by hand, the `iso` argument (default:
`Shin Megami Tensei - Persona.iso` in the current folder) must be the disc image that mod was made for.
When a mod patches the whole disc image, the launcher keeps the result as `game/Persona.modded.iso` and
passes it as the `iso` argument; use the same file.

Every other guest path maps to a file under `root`. `sceIoOpen` and `sceIoGetstat` (both the port's own
versions) refuse a path with a `..` part or with a `:` after the device name. `sceIoRename`, `sceIoDopen`,
`sceIoDread` and `sceIoDclose`, which the game never calls, are refused outright. Item 56 explains why.

The controls are in the [README](../README.md#controls). Without the SDL3 window (a build without
`PERSONA_BAISER_DIR`), the keyboard and an XInput controller work.

**Saves** go to `extracted/ms/PSP/SAVEDATA/` (one folder per slot, plain files). The system
screens the PSP itself would draw (the save/load slot list, Yes/No messages) appear as a panel
over the game; Z (pad A) confirms and X (pad B) goes back, as the game's own prompts say ✕ and ○.

Options, all off by default:
- `PERSONA_MODS=<folders>`, one per line, the first winning a file: texture packs (a folder with
  `textures.ini`, GPU renderer only), files named like the disc's, which replace them, and `.xdelta` or
  `.vcdiff` patches for single disc files (src/mods_persona.c, item 52). Folders named JP, JPN, Japan, PAL,
  EU, EUR or Europe are passed over. The game also skips, with a `mods:` log line, any patch made for the
  EBOOT or for the whole disc image: one whose source file name (the name xdelta3 stores in the patch, else
  the patch's own name without its extension) contains "eboot" or ends in ".iso". The launcher applies
  those when it builds the game (item 56). The launcher sets this option from the mods switched on in
  `<home>/mods`, in the order set on its Mods screen (`mod_order` in settings.json, then by name). A mod the
  launcher downloaded keeps where it came from in `persona-mod.json`, which the game passes over like any file
  not named like one of the disc's. Agreeing to a mod that changes the game's code (`code_mods` in
  settings.json) happens only through its On button (`set_mod_on`); the page's other saves leave that list as
  it is, and replacing such a mod takes the agreement back before its new files go in. A settings.json the
  launcher can't read is kept as `settings.json.bad-<seconds>` and the defaults are used.
- `PERSONA_BUILT_MODS=1` tells the game it was built with EBOOT or disc mods; RetroAchievements then stay
  paused, so nothing unlocks (src/ra_persona.c; any value counts). The launcher sets it when
  `game/mods.txt` lists any built-in patches.
- `PERSONA_IMPORT_PPSSPP=<folder>` imports PPSSPP's saves the first time the game reads or writes
  a save. The folder is PPSSPP's memory stick or its `PSP/SAVEDATA`. PPSSPP keeps Persona's saves
  encrypted; the port decrypts them into its own folder and leaves saves it already has
  untouched (item 48).
- `PERSONA_DUNGEON_FPS=20|30|60` sets the frame rate of first-person dungeons, which the game otherwise runs
  unevenly at about 40; the game moves a set step per frame, so it sets the walking speed too (item 55). The
  launcher's "Dungeon frame rate" option sets it.
- `PERSONA_ENCOUNTER_STEPS=<percent>` scales the steps a dungeon walk takes before random battles can start:
  200 doubles them, 50 halves them (item 54). The launcher's "Dungeon battles" option sets it.
- `PERSONA_PSP_SPEED=1` makes each frame take as many vblanks as its CPU and GPU work would take
  on a PSP, so the game slows down where the PSP did (item 46).
- `PERSONA_MASTER_VOLUME=<0-100>` turns all sound down to that percentage of the game's own level.
  `PERSONA_MUSIC_VOLUME`, `PERSONA_EFFECTS_VOLUME` and `PERSONA_MOVIE_VOLUME` do the same for one kind of sound;
  music in a movie counts as movie sound. `PERSONA_ECHO=0` removes the echo the game puts on many sound effects.
  `PERSONA_AUDIO_LARGE_BUFFER=1` helps against gaps on a busy PC: it keeps about 151 ms of sound ready instead
  of 58, so all sound is heard about 93 ms later (item 15). The launcher's Sound screen sets all six.
- `PERSONA_AUDIO_WAV=build/audio.wav` writes the game's sound to a WAV file instead of the
  speakers, headless runs included.

### RetroAchievements

RetroAchievements' set for the game runs in casual mode when the save root (`PERSONA_SAVE_ROOT`, else `root`)
holds `retroachievements.json`, a sign-in token (src/ra_persona.c). The launcher's Achievements screen makes
that file by running the game as

```
persona.exe --ra-login <folder>
```

with the user name and password on stdin, one line each; it prints `ok` and the player's name, or `error`
and why, and keeps only the token RetroAchievements answers with. To try it by hand, sign in into a test
folder, then start a windowed run with `PERSONA_SAVE_ROOT` pointing at it. Headless runs (`seconds` > 0)
leave RetroAchievements off, so they still repeat exactly. Mods that replace or patch disc files pause
the achievements, and so does `PERSONA_BUILT_MODS`; texture packs don't. RetroAchievements' lines in the
log start
`persona: RetroAchievements:` and `persona: rcheevos:`.

### GPU renderer

In the `PERSONA_BAISER_DIR` build:
- `PERSONA_RENDERER=baiser` draws the game on the GPU (Direct3D 12, Vulkan or Metal). Without it, or
  when no GPU is found (`persona: no GPU backend, drawing in software`), the software renderer
  draws as before. The launcher always sets it. VRAM, which the game's CPU and the screenshots
  read, gets the GPU's picture when it is read (item 44).
- `PERSONA_SCALE=<1-8>` draws at that many times 480×272 (default 1). `0` picks the smallest
  whole multiple that covers the display's height (8 on a 2160-pixel-high display).
- `PERSONA_MSAA=<2|4|8>` turns on multisample anti-aliasing, reduced to what the GPU supports.
- `PERSONA_ANISOTROPY=<2-16>` turns on anisotropic filtering with that many samples, so floors and
  walls seen at a slant stay sharp.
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

  Each entry but `shot`, `wait` and `quit` is logged as `persona: live <seconds>:<entry>`; a line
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
[research.md](research.md).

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
