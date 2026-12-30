<#
.SYNOPSIS
  Builds the launcher's setup kit: everything it needs to build the game on the player's PC.

.DESCRIPTION
  The game's code is recompiled from the player's own disc, so it is compiled on their PC. The kit holds:
    zig\              the compiler (zig, MIT; its clang and lld are LLVM, Apache-2.0 with LLVM exception), with
                      only what a x86_64-windows-gnu build reads
    allegrexrecomp.exe the recompiler
    include\          psprecomp's headers, which the generated C includes
    lib\              the port's own code, already compiled: its objects and static libraries
    build.json        the compile and link command lines (see launcher/src/setup.rs)
    LICENSE, THIRD-PARTY.txt, RUST-LICENSES.txt  the port's licence, every other part's, the launcher's Rust packages'
  -BuildDir is a build made with cmake/zig-toolchain.cmake, so its objects link with what the kit compiles.

.EXAMPLE
  .\launcher\scripts\setup-kit.ps1 -BuildDir build\game-zig -Zig build\tools\zig-x86_64-windows-0.17.1 -OutDir build\release\setup
#>
param(
  [Parameter(Mandatory)] [string] $BuildDir,
  [Parameter(Mandatory)] [string] $Zig,
  [Parameter(Mandatory)] [string] $OutDir
)
$ErrorActionPreference = "Stop"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$BuildDir = (Resolve-Path $BuildDir).Path
$Zig = (Resolve-Path $Zig).Path
# the kit links the GPU renderer and FFmpeg: a build without them cannot make one
if (-not (Test-Path -LiteralPath "$BuildDir\baiser\libbaiser.a")) { throw "$BuildDir has no GPU renderer: configure it with PERSONA_BAISER_DIR (and FFMPEG_DIR), see docs/building.md." }
if (Test-Path -LiteralPath $OutDir) { throw "$OutDir exists: give a new folder." }
New-Item -ItemType Directory -Path $OutDir | Out-Null
$OutDir = (Resolve-Path $OutDir).Path

# zig: its compiler, licence, and the parts of lib\ a Windows build reads
$z = Join-Path $OutDir "zig"
New-Item -ItemType Directory -Path $z, "$z\lib\libc\include" | Out-Null
Copy-Item -LiteralPath "$Zig\zig.exe", "$Zig\LICENSE" -Destination $z
foreach ($part in "std", "compiler_rt", "include", "libcxx", "libcxxabi", "libunwind", "c", "compiler_rt.zig", "c.zig", "ubsan_rt.zig", "zig.h") {
  Copy-Item -LiteralPath "$Zig\lib\$part" -Destination "$z\lib" -Recurse
}
Copy-Item -LiteralPath "$Zig\lib\libc\mingw" -Destination "$z\lib\libc" -Recurse
Copy-Item -LiteralPath "$Zig\lib\libc\include\any-windows-any" -Destination "$z\lib\libc\include" -Recurse

Copy-Item -LiteralPath "$BuildDir\external\psprecomp\tools\allegrexrecomp\allegrexrecomp.exe" -Destination $OutDir
Copy-Item -LiteralPath "$root\external\psprecomp\include" -Destination $OutDir -Recurse

# The port's code: the game's own objects, then its libraries in link order
$lib = Join-Path $OutDir "lib"
New-Item -ItemType Directory -Path $lib | Out-Null
$objects = Get-ChildItem -LiteralPath "$BuildDir\CMakeFiles\persona_host.dir\src" -Filter *.obj
$objects | Copy-Item -Destination $lib
$libraries = @(
  "third_party\at3_standalone\libat3_standalone.a",
  "rl_achievements\librl_achievements.a",
  "external\psprecomp\tools\allegrexrecomp\liballegrex_core.a",
  "baiser\libbaiser.a",
  "external\psprecomp\libpsprecomp.a",
  "baiser\libbaiser_prims.a",
  "baiser\libbaiser_deps.a",
  "_deps\sdl3-build\libSDL3.a"
)
foreach ($l in $libraries) { Copy-Item -LiteralPath "$BuildDir\$l" -Destination $lib }
$cache = [IO.File]::ReadAllText("$BuildDir\CMakeCache.txt")
foreach ($name in "AVCODEC_LIB", "AVUTIL_LIB") {
  Copy-Item -LiteralPath ([regex]::Match($cache, "(?m)^$name`:FILEPATH=(.+)$").Groups[1].Value.Trim()) -Destination $lib
}
# the licences THIRD-PARTY.txt points to
$ffmpeg = [regex]::Match($cache, "(?m)^FFMPEG_DIR:PATH=(.+)$").Groups[1].Value.Trim()
Copy-Item -LiteralPath "$ffmpeg\COPYING.LGPLv2.1" -Destination "$lib\FFmpeg-COPYING.LGPLv2.1"
Copy-Item -LiteralPath "$root\third_party\at3_standalone\COPYING.LGPLv2.1" -Destination "$lib\at3_standalone-COPYING.LGPLv2.1"
$ach = "$root\external\RecompAchievements"
Copy-Item -LiteralPath "$ach\LICENSE" -Destination "$lib\RecompAchievements-LICENSE.txt"
Copy-Item -LiteralPath "$ach\sdk\third_party\rcheevos\LICENSE" -Destination "$lib\rcheevos-LICENSE.txt"
Copy-Item -LiteralPath "$ach\sdk\third_party\cjson\LICENSE" -Destination "$lib\cJSON-LICENSE.txt"
Copy-Item -LiteralPath "$root\external\psprecomp\LICENSE" -Destination "$lib\psprecomp-LICENSE.txt"
$baiser = [regex]::Match($cache, "(?m)^PERSONA_BAISER_DIR:PATH=(.+)$").Groups[1].Value.Trim()
Copy-Item -LiteralPath "$baiser\LICENSE" -Destination "$lib\BaiserPortableRenderer-LICENSE.txt"
$deps = "$BuildDir\_deps"
Copy-Item -LiteralPath "$deps\sdl3-src\LICENSE.txt" -Destination "$lib\SDL-LICENSE.txt"
Copy-Item -LiteralPath "$deps\sdl3-src\src\hidapi\LICENSE-bsd.txt" -Destination "$lib\hidapi-LICENSE.txt"
Copy-Item -LiteralPath "$deps\sdl3-src\src\video\yuv2rgb\LICENSE" -Destination "$lib\yuv2rgb-LICENSE.txt"
Copy-Item -LiteralPath "$deps\basisu-src\LICENSE" -Destination "$lib\BasisUniversal-LICENSE.txt"
Copy-Item -LiteralPath "$deps\basisu-src\NOTICE" -Destination "$lib\BasisUniversal-NOTICE.txt"
Copy-Item -LiteralPath "$deps\basisu-src\zstd\LICENSE" -Destination "$lib\zstd-LICENSE.txt"
Copy-Item -LiteralPath "$deps\miniz-src\LICENSE" -Destination "$lib\miniz-LICENSE.txt"
Copy-Item -LiteralPath "$deps\bcdec-src\LICENSE" -Destination "$lib\bcdec-LICENSE.txt"
Copy-Item -LiteralPath "$root\LICENSE", "$root\launcher\THIRD-PARTY.txt" -Destination $OutDir
python -I "$root\launcher\scripts\rust-licenses.py" "$OutDir\RUST-LICENSES.txt"
if ($LASTEXITCODE) { throw "The Rust packages' licences could not be collected (exit code $LASTEXITCODE)." }
$system = "winmm", "winhttp", "pthread", "bcrypt", "xinput9_1_0", "m", "kernel32", "user32", "gdi32", "imm32", "ole32", "oleaut32", "version", "uuid", "advapi32", "setupapi", "shell32", "dinput8", "winspool", "comdlg32"

$target = "zig/zig.exe", "-target", "x86_64-windows-gnu"
$build = [ordered]@{
  compile = @($target[0], "cc") + $target[1..2] + @("-O3", "-DNDEBUG", "-std=gnu11", "-g0", "-w", "-DPSPRECOMP_REAL_THREADS=1", "-I{gen}", "-I{setup}/include", "-c", "{src}", "-o", "{obj}")
  link    = @($target[0], "c++") + $target[1..2] + @("-O3") +
            @($objects | ForEach-Object { "{setup}/lib/$($_.Name)" }) + @("{objs}") +
            @(($libraries | ForEach-Object { Split-Path $_ -Leaf }) + "libavcodec.a", "libavutil.a" | ForEach-Object { "{setup}/lib/$_" }) +
            @($system | ForEach-Object { "-l$_" }) + @("-o", "{out}")
}
# UTF-8 without BOM, for serde_json
[IO.File]::WriteAllText("$OutDir\build.json", ($build | ConvertTo-Json -Depth 3), (New-Object Text.UTF8Encoding $false))
$size = (Get-ChildItem -LiteralPath $OutDir -Recurse -File | Measure-Object Length -Sum).Sum
Write-Output ("Setup kit in {0}: {1:N0} MB" -f $OutDir, ($size / 1MB))
