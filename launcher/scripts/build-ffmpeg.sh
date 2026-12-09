#!/bin/sh
# Builds the FFmpeg the release links (H.264 decoding only, LGPL-2.1, static) with zig, for setup-kit.ps1.
# Run from Git Bash on Windows, with mingw32-make (or make) on PATH:
#   launcher/scripts/build-ffmpeg.sh ffmpeg-4.4.5.tar.xz <zig folder> <out folder>
# The tarball is checked against FFmpeg's signature beforehand (ffmpeg.org/download.html).
# Nothing of this PC goes into the libraries: no debug info (-g0), zig's cache in a neutral folder (each object
# names the temp file it was compiled through), and the compiler called by bare name (FFmpeg keeps its configure
# line in libavutil).
set -eu
tarball=$(realpath "$1"); zig=$(realpath "$2")/zig.exe; out=$(realpath -m "$3")
[ -e "$out" ] && { echo "$out exists: give a new folder." >&2; exit 1; }
work=$(mktemp -d)                         # FFmpeg's configure cannot take spaces in its path
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/bin" "$work/tmp"
for t in cc ar ranlib; do printf '#!/bin/sh\nexec "%s" %s ${ZIG_TARGET:+-target $ZIG_TARGET} "$@"\n' "$zig" "$t" > "$work/bin/z$t"; done
sed -i 's/ \${ZIG_TARGET:+-target \$ZIG_TARGET}//' "$work/bin/zar" "$work/bin/zranlib"
# zig's linker refuses these GNU ld options, which configure adds for mingw
cat > "$work/bin/zld" <<'L'
#!/bin/sh
for a; do shift; case "$a" in -Wl,--nxcompat,--dynamicbase|-Wl,--high-entropy-va|-Wl,--pic-executable,-e,*|-Wl,--image-base,*) ;; *) set -- "$@" "$a" ;; esac; done
exec zcc "$@"
L
chmod +x "$work/bin/"*
export PATH="$work/bin:$PATH" ZIG_TARGET=x86_64-windows-gnu TMPDIR="$work/tmp"
export ZIG_GLOBAL_CACHE_DIR="${PERSONA_ZIG_CACHE:-C:/Users/Public/persona-zig-cache}" ZIG_LOCAL_CACHE_DIR="${PERSONA_ZIG_CACHE:-C:/Users/Public/persona-zig-cache}"
cd "$work" && tar -xf "$tarball" && cd ffmpeg-*
./configure --prefix=../out --target-os=mingw32 --arch=x86_64 --cc=zcc --ld=zld --ar=zar --ranlib=zranlib --nm=nm \
  --enable-cross-compile --extra-cflags=-g0 --disable-everything --disable-programs --disable-doc --disable-network \
  --disable-autodetect --disable-x86asm --disable-debug --enable-decoder=h264 --enable-parser=h264 --disable-avformat \
  --disable-avdevice --disable-avfilter --disable-swscale --disable-swresample --disable-postproc --enable-static --disable-shared
make=$(command -v mingw32-make || command -v make)
"$make" -j"$(nproc)" SHELL=sh
"$make" install SHELL=sh
mkdir -p "$out" && cp -r ../out/include ../out/lib "$out/" && cp COPYING.LGPLv2.1 "$out/"
echo "FFmpeg in $out"
