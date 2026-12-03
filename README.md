# Persona PSP recomp

A static recompilation of *Shin Megami Tensei: Persona* (PSP, ULUS-10432) to a native Windows
executable, built on [psprecomp](https://github.com/sp00nznet/psprecomp). The submodule tracks
our fork ([vVKamiVv/psprecomp](https://github.com/vVKamiVv/psprecomp), branch `persona`), which
carries psprecomp fixes found with this game.

Status: early bring-up; the game plays into its first battle. See [docs/research.md](docs/research.md).

## No game data here

This repository holds only our own code and notes. It contains no ISO, no EBOOT, no assets,
no decryption keys, and no C generated from the game's code: you generate that locally from
your own dump. You need your own copy of the game.

## License

Our code is MIT-licensed; see [LICENSE](LICENSE). The license does not cover the game, its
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

`persona.exe [image] [root] [seconds] [iso]` runs the game headless for `seconds`, reading disc
sectors straight from the ISO, then prints a report and saves the screen to `build/last_frame.ppm`.
With `seconds` = 0 it opens a window instead and runs until you close it:

```
build/game/Release/persona.exe extracted/EBOOT.reloc.prx extracted 0
```

Tests (host code only): `ctest --test-dir build/game -C Release`

Controls: arrows = d-pad, Z = ✕, X = ○, A = □, S = △, Q/W = L/R, Enter = Start,
Backspace = Select, or an XInput controller.

Status: a new game plays through the opening into the school (free roam and the first-person
corridor), and saving at the Agastya Tree, loading, and Suspend/CONTINUE work. From a suspend
save at Mikage Hospital, the hospital, a movie and the first, scripted battle run headless. Music
and sound effects play in window mode, and movies play when built with FFmpeg (see Build).

Headless runs can be scripted and captured frame by frame. Times and frame numbers count frames
the game has presented (59.94 per second), and the game's clocks follow emulated time from a
fixed date. So a run mostly lands on the same frames every time; movies and some cutscenes can
still differ (docs/research.md, item 23). The `seconds` argument is still wall time:

- `PERSONA_INPUT="35:start,44:cross,50:left/2"` presses buttons at those seconds for 0.15 s
  (`/2` holds for 2 seconds, e.g. to walk), saving the screen before each press as
  `build/shot_NN.ppm`. In first person, tap turns with `/0.1`: a 0.15 s press can turn twice.
- `PERSONA_FRAMES=3560-3700` saves each of those frames as `fNNNNNN.ppm` in `PERSONA_FRAMES_DIR`
  (default `build/frames`, which must exist). `PERSONA_SHOT_EVERY=2` saves one every 2 seconds
  as `build/auto_NNN.ppm`.
- `PERSONA_TRACE_FRAMES=3595-3596` logs to stderr every GPU command and primitive drawn after
  each of those frames, which make the next frame (here 3596-3597).

`tools/ppm2png.py` converts captures to PNG, `tools/contact_sheet.py` tiles many into one, and
`tools/odd_frames.py` lists pictures that differ from both neighbours (one-frame glitches).

### Comparing with PPSSPP

The same script can be played in PPSSPP, and the frames compared:

1. Make a private copy of a PPSSPP Windows build: `PPSSPPWindows64.exe` plus its `assets/`,
   in a folder of its own (e.g. `build/ppsspp_gui`). Give it a
   `memstick/PSP/SYSTEM/ppsspp.ini` with `RemoteDebuggerOnStartup = True` and
   `RemoteISOPort = 45678` under `[General]`, and `SoftwareRenderer = True`,
   `InternalResolution = 1` and `GraphicsBackend = 2 (DIRECT3D11)` under `[Graphics]`.
   PPSSPP's headless build can't serve its debugger on Windows. While its debugger runs,
   PPSSPP reports the PC's local address and port to report.ppsspp.org.
2. `python -I tools/save_to_ppsspp.py extracted/ms/PSP/SAVEDATA build/ppsspp_gui/memstick/PSP/SAVEDATA`
   copies our saves there. PPSSPP reads them as unencrypted saves.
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
PPSSPP saves can't be imported yet, because they are stored encrypted.

## Requirements

- Windows, Visual Studio 2022 Build Tools (C++ workload), CMake, Python 3.
