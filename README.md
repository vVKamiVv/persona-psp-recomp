# Persona PSP recomp

A static recompilation of *Shin Megami Tensei: Persona* (PSP, ULUS-10432) to a native Windows
executable, built on [psprecomp](https://github.com/sp00nznet/psprecomp).

Status: early bring-up; a new game reaches the first field. See [docs/research.md](docs/research.md).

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
corridor), and saving at the Agastya Tree, loading, and Suspend/CONTINUE work. Music and sound
effects play in window mode, and movies play when built with FFmpeg (see Build).

`PERSONA_AUDIO_WAV=build/audio.wav` writes the game's sound to a WAV file instead of the
speakers, including in headless runs.

Saves go to `extracted/ms/PSP/SAVEDATA/` (one folder per slot, plain files). The system
screens the PSP itself would draw (the save/load slot list, Yes/No messages) appear as a panel
over the game; Z (pad A) confirms and X (pad B) goes back, as the game's own prompts say ✕ and ○.
PPSSPP saves can't be imported yet, because they are stored encrypted.

## Requirements

- Windows, Visual Studio 2022 Build Tools (C++ workload), CMake, Python 3.
