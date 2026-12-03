# at3_standalone (ATRAC3 / ATRAC3+ decoders)

FFmpeg's ATRAC3 and ATRAC3+ decoders, as extracted to stand alone by the PPSSPP project
(`ext/at3_standalone`, PPSSPP commit 2117d8ae8e8c). Persona's music is ATRAC3+.

**License: LGPL-2.1-or-later** (see `COPYING.LGPLv2.1`), not the MIT license of the rest of
this repository. The files with FFmpeg's LGPL header are copied unchanged. These files were
written for this repository and are under the same LGPL terms:

- `compat.h`: FFmpeg libavutil macros
- `compat.cpp`: `av_log`
- `at3_decoders.h` and `at3_c.cpp`: the C interface
- `shim/`: stand-ins for the PPSSPP headers the extracted code includes

The game links this folder as a static library. Since the game is built from source, anyone can
change this library and relink.
