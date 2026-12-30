#!/bin/sh
# The setup kit for Linux and macOS: what the launcher needs to build the game on the player's PC (the
# Windows one is setup-kit.ps1). The game's code is recompiled from the player's own disc, so it is compiled
# there, with zig. The kit holds:
#   zig/              the compiler (MIT; its clang and lld are LLVM), with only what this system's build reads
#   allegrexrecomp    the recompiler
#   include/          psprecomp's headers, which the generated C includes
#   lib/              the port's own code, already compiled: its objects, its static libraries, and
#                     libpersona_runtime (the renderer, SDL3 and FFmpeg), which setup copies beside the game
#   build.json        the compile and link command lines (see launcher/src/setup.rs)
#   LICENSE, THIRD-PARTY.txt, RUST-LICENSES.txt  the port's licence, every other part's, the launcher's Rust packages'
# <build dir> is a build configured with -DPERSONA_RUNTIME_SHARED=ON, the renderer and FFmpeg.
#   launcher/scripts/setup-kit.sh <build dir> <zig dir> <out dir>
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
build=$(cd "$1" && pwd); zig=$(cd "$2" && pwd); out=$3
[ -e "$out" ] && { echo "$out exists: give a new folder." >&2; exit 1; }
case "$(uname -s)" in
  Linux)  target=x86_64-linux-gnu.2.35; runtime=libpersona_runtime.so; libc=glibc
          headers="generic-glibc any-linux-any x86-linux-any x86-linux-gnu"
          system='"-lm", "-lpthread", "-ldl", "-Wl,-rpath,$ORIGIN", "-Wl,--export-dynamic"'
          whole='"-Wl,--whole-archive", "{setup}/lib/libpsprecomp.a", "-Wl,--no-whole-archive"' ;;
  Darwin) target=aarch64-macos.11.0; runtime=libpersona_runtime.dylib; libc=darwin
          headers="any-darwin-any"
          system='"-Wl,-rpath,@executable_path"'
          whole='"-Wl,-force_load,{setup}/lib/libpsprecomp.a"' ;;
  *) echo "Linux or macOS only: Windows has setup-kit.ps1." >&2; exit 1 ;;
esac
[ -f "$build/$runtime" ] || { echo "$build has no $runtime: configure it with -DPERSONA_RUNTIME_SHARED=ON and the renderer." >&2; exit 1; }
mkdir -p "$out/zig/lib/libc/include" "$out/lib"
out=$(cd "$out" && pwd)

# zig: its compiler, licence, and the parts of lib/ a build for this system reads
cp "$zig/zig" "$zig/LICENSE" "$out/zig/"
for part in std compiler_rt include libcxx libcxxabi libunwind c compiler_rt.zig c.zig ubsan_rt.zig zig.h; do
  cp -R "$zig/lib/$part" "$out/zig/lib/"
done
cp -R "$zig/lib/libc/$libc" "$out/zig/lib/libc/"
for h in $headers; do cp -R "$zig/lib/libc/include/$h" "$out/zig/lib/libc/include/"; done

cp "$build/external/psprecomp/tools/allegrexrecomp/allegrexrecomp" "$out/"
cp -R "$root/external/psprecomp/include" "$out/"

# The port's code: the game's own objects, its libraries in link order, the runtime library.
# psprecomp goes in whole and exported: the runtime library calls parts of it the game never does.
objects=$(cd "$build/CMakeFiles/persona_host.dir/src" && ls *.o)
for o in $objects; do cp "$build/CMakeFiles/persona_host.dir/src/$o" "$out/lib/"; done
libraries="third_party/at3_standalone/libat3_standalone.a rl_achievements/librl_achievements.a external/psprecomp/tools/allegrexrecomp/liballegrex_core.a"
for l in $libraries external/psprecomp/libpsprecomp.a; do cp "$build/$l" "$out/lib/"; done
cp "$build/$runtime" "$out/lib/"
# the licences THIRD-PARTY.txt points to
ffmpeg=$(sed -n 's/^FFMPEG_DIR:PATH=//p' "$build/CMakeCache.txt")
cp "$ffmpeg/COPYING.LGPLv2.1" "$out/lib/FFmpeg-COPYING.LGPLv2.1"
cp "$root/third_party/at3_standalone/COPYING.LGPLv2.1" "$out/lib/at3_standalone-COPYING.LGPLv2.1"
ach="$root/external/RecompAchievements"
cp "$ach/LICENSE" "$out/lib/RecompAchievements-LICENSE.txt"
cp "$ach/sdk/third_party/rcheevos/LICENSE" "$out/lib/rcheevos-LICENSE.txt"
cp "$ach/sdk/third_party/cjson/LICENSE" "$out/lib/cJSON-LICENSE.txt"
cp "$root/external/psprecomp/LICENSE" "$out/lib/psprecomp-LICENSE.txt"
baiser=$(sed -n 's/^PERSONA_BAISER_DIR:PATH=//p' "$build/CMakeCache.txt")
cp "$baiser/LICENSE" "$out/lib/BaiserPortableRenderer-LICENSE.txt"
deps="$build/_deps"
cp "$deps/sdl3-src/LICENSE.txt" "$out/lib/SDL-LICENSE.txt"
cp "$deps/sdl3-src/src/hidapi/LICENSE-bsd.txt" "$out/lib/hidapi-LICENSE.txt"
cp "$deps/sdl3-src/src/video/yuv2rgb/LICENSE" "$out/lib/yuv2rgb-LICENSE.txt"
cp "$deps/basisu-src/LICENSE" "$out/lib/BasisUniversal-LICENSE.txt"
cp "$deps/basisu-src/NOTICE" "$out/lib/BasisUniversal-NOTICE.txt"
cp "$deps/basisu-src/zstd/LICENSE" "$out/lib/zstd-LICENSE.txt"
cp "$deps/miniz-src/LICENSE" "$out/lib/miniz-LICENSE.txt"
cp "$deps/bcdec-src/LICENSE" "$out/lib/bcdec-LICENSE.txt"
cp "$root/LICENSE" "$root/launcher/THIRD-PARTY.txt" "$out/"
python3 -I "$root/launcher/scripts/rust-licenses.py" "$out/RUST-LICENSES.txt"

list() { for x; do printf ', "{setup}/lib/%s"' "$(basename "$x")"; done; }
cat > "$out/build.json" <<EOF
{
  "compile": ["zig/zig", "cc", "-target", "$target", "-O3", "-DNDEBUG", "-std=gnu11", "-g0", "-w", "-DPSPRECOMP_REAL_THREADS=1", "-I{gen}", "-I{setup}/include", "-c", "{src}", "-o", "{obj}"],
  "link": ["zig/zig", "cc", "-target", "$target", "-O3"$(list $objects), "{objs}", $whole$(list $libraries $runtime), $system, "-o", "{out}"],
  "copy": ["{setup}/lib/$runtime"]
}
EOF
echo "Setup kit in $out: $(du -sh "$out" | cut -f1)"
