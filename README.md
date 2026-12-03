# Persona PSP recomp

A static recompilation of *Shin Megami Tensei: Persona* (PSP, ULUS-10432) to a native Windows
executable, built on [psprecomp](https://github.com/sp00nznet/psprecomp).

Status: research done, recompiler bring-up starting. See [docs/research.md](docs/research.md).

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

Build steps come once the recompiler runs on the game.

## Requirements

- Windows, Visual Studio 2022 Build Tools (C++ workload), CMake, Python 3.
