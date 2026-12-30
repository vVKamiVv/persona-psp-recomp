# Building from source

For working on the port. To play, use the launcher ([README](../README.md#play)). Running, testing and
debugging a build are in [running.md](running.md).

## Requirements

- Windows, Visual Studio 2022 Build Tools (C++ workload), CMake, Python 3.
- Or Linux with gcc, CMake, Ninja and Python 3, built with `PERSONA_BAISER_DIR`.
- For the launcher: Rust and the Tauri CLI (`cargo install tauri-cli --version "^2"`).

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
  Headless pictures match the Windows build byte for byte. macOS builds in CI; it is not played yet.
- **Without the game**: with `generated/` empty (or `-DPERSONA_HOST_ONLY=ON`), CMake builds the port's
  own code (`persona_host`), `allegrexrecomp` and the tests, but not `persona`. CI
  ([.github/workflows/ci.yml](../.github/workflows/ci.yml)) builds that way on Windows, Linux and macOS,
  and builds and tests the launcher on all three.
- **Linux and macOS releases**: `-DPERSONA_RUNTIME_SHARED=ON` builds the renderer, SDL3 and FFmpeg as one
  shared library, so the player's zig links only C; `launcher/scripts/setup-kit.sh` makes the setup kit, and
  [.github/workflows/release-unix.yml](../.github/workflows/release-unix.yml) packages both systems.

## The launcher and releases

The launcher ([launcher/](../launcher)) is a Tauri app. `cargo build --release --features release` in
`launcher/` builds it; `cargo test --release` runs its tests. It sets the game up with the setup kit in
`setup\` beside it: zig, the recompiler, psprecomp's headers, the port's own code compiled with zig,
and `build.json` with the compile and link command lines. It also holds the licence texts of everything in the kit and
the launcher (`launcher/scripts/rust-licenses.py` collects the Rust packages', and needs Python 3). The kit is made by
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
   with the bold headlines of the version's [CHANGELOG.md](../CHANGELOG.md) section, and a link to the
   release, as its notes. It then packs
   `Persona-<version>-windows-x64.zip` (the launcher, `setup\`, `recomplauncher.json`, LICENSE and
   THIRD-PARTY.txt) and writes `SHA256SUMS.txt` (without `latest.json`, which the Linux and macOS
   workflow rewrites). The version comes from `launcher/Cargo.toml`, and [CHANGELOG.md](../CHANGELOG.md)
   must have its `## v<version>` section before the build starts, or the script stops. `-OutDir` must
   be a new folder. zig is taken from `build/tools/zig-x86_64-windows-0.17.1` and
   FFmpeg from `build/tools/ffmpeg-zig-release` unless `-Zig` or `-FFmpeg` name others. The
   updater's key is `updater.key` and `updater.key.password` in `-KeyDir`, by default
   `%USERPROFILE%\.persona-psp-recomp`.
3. Upload `Persona-Setup.exe`, its `.sig`, `latest.json`, the zip and `SHA256SUMS.txt` to the GitHub
   release `v<version>`. Installed launchers find it through `releases/latest/download/latest.json`.
4. Publishing the release starts [release-unix.yml](../.github/workflows/release-unix.yml): it builds the
   Linux AppImage and the macOS app with BaiserPortableRenderer v0.3.4, checks that the kit links, uploads
   them with RecompLauncher's downloads and adds them to `latest.json`. It signs with the same updater key,
   kept in the repository's secrets `TAURI_SIGNING_PRIVATE_KEY` and `TAURI_SIGNING_PRIVATE_KEY_PASSWORD`.
