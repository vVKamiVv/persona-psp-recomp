<#
.SYNOPSIS
  Builds a release: Persona-Setup.exe, its updater signature, latest.json, the portable zip for RecompLauncher and
  SHA-256 sums.

.DESCRIPTION
  1. The port's own code is built with zig (cmake/zig-toolchain.cmake) in build\release-zig, without debug info,
     with source paths mapped and zig's cache in a neutral folder, so nothing of this PC is in its objects.
     -FFmpeg is FFmpeg built the same way by build-ffmpeg.sh. generated\ must hold the C emitted from your own
     EBOOT: the game is linked here once, which proves the kit links; its code is not shipped.
  2. setup-kit.ps1 makes the setup kit (the compiler, the recompiler and those objects) in <OutDir>\setup.
  3. The launcher is built twice with its own C runtime (+crt-static) and build paths remapped: as Persona.exe for
     the portable zip, and with the "installer" feature, the kit inside, as Persona-Setup.exe.
  4. Every file that goes out is searched for this PC's user name and folders; any hit stops the release.
  5. The Setup is signed for the updater with the key in -KeyDir (updater.key and updater.key.password, read into
     environment variables for the signing command only and never printed), and latest.json is written for the
     GitHub release v<version>, its notes the bold headlines of that version's CHANGELOG.md section and a link.
  6. Persona-<version>-windows-x64.zip is Persona.exe, setup\, recomplauncher.json, LICENSE and THIRD-PARTY.txt:
     what RecompLauncher installs (it runs no installers), and a portable copy when unzipped by hand.

  Upload Persona-Setup.exe, Persona-Setup.exe.sig, latest.json, the zip and SHA256SUMS.txt to the release v<version>.

.EXAMPLE
  .\launcher\scripts\release.ps1 -OutDir build\release -BaiserDir ..\BaiserPortableRenderer
#>
param(
  [Parameter(Mandatory)] [string] $OutDir,
  [Parameter(Mandatory)] [string] $BaiserDir,
  [string] $Zig,
  [string] $FFmpeg,
  [string] $NotesFile,
  [string] $KeyDir = (Join-Path $env:USERPROFILE ".persona-psp-recomp"),
  [string] $Repo = "vVKamiVv/persona-psp-recomp"
)
$ErrorActionPreference = "Stop"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
if (-not $Zig) { $Zig = Join-Path $root "build\tools\zig-x86_64-windows-0.17.1" }
if (-not $FFmpeg) { $FFmpeg = Join-Path $root "build\tools\ffmpeg-zig-release" }
if (-not $NotesFile) { $NotesFile = Join-Path $root "CHANGELOG.md" }
$Zig = (Resolve-Path $Zig).Path
$FFmpeg = (Resolve-Path $FFmpeg).Path
$BaiserDir = (Resolve-Path $BaiserDir).Path
if (Test-Path -LiteralPath $OutDir) { throw "$OutDir exists: give a new folder." }

# Native tools report progress on stderr, which Windows PowerShell turns into errors when output is redirected
function Invoke-Native([string] $What, [scriptblock] $Block) {
  $eap = $ErrorActionPreference
  $ErrorActionPreference = "Continue"
  try { & $Block } finally { $ErrorActionPreference = $eap }
  if ($LASTEXITCODE) { throw "$What failed (exit code $LASTEXITCODE)." }
}

$manifest = [IO.File]::ReadAllText((Join-Path $root "launcher\Cargo.toml"))
$version = [regex]::Match($manifest, '(?m)^version\s*=\s*"([^"]+)"').Groups[1].Value
# the "## v<version>" section of the changelog, which latest.json's notes are made from: checked before the long build
$section = [regex]::Match([IO.File]::ReadAllText((Resolve-Path -LiteralPath $NotesFile)), "(?ms)^## v$([regex]::Escape($version))\b[^\n]*\n(.*?)(?=^## |\z)")
if (-not $section.Success) { throw "$NotesFile has no '## v$version' section for the version in launcher\Cargo.toml." }
$key = Join-Path $KeyDir "updater.key"
$password = Join-Path $KeyDir "updater.key.password"
foreach ($f in $key, $password) { if (-not (Test-Path -LiteralPath $f)) { throw "The updater key is missing: $f" } }

# 1. The port's code. Each object names the temp file zig compiled it through, in zig's cache: a neutral one.
$env:ZIG = Join-Path $Zig "zig.exe"
$env:ZIG_GLOBAL_CACHE_DIR = $env:ZIG_LOCAL_CACHE_DIR = "C:\Users\Public\persona-zig-cache"
$fwd = { param($p) $p.Replace('\', '/') }
# Through CFLAGS, read on a fresh configure: it keeps the quotes paths with spaces need, which Windows PowerShell
# would drop from a -D argument
$env:CFLAGS = $env:CXXFLAGS = "-g0 `"-ffile-prefix-map=$(& $fwd $root)=persona`" `"-ffile-prefix-map=$(& $fwd $BaiserDir)=bpr`""
$build = Join-Path $root "build\release-zig"
Remove-Item -LiteralPath (Join-Path $build "CMakeCache.txt") -ErrorAction SilentlyContinue
try {
  Invoke-Native "Configuring the game" {
    cmake -S $root -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_TOOLCHAIN_FILE=$root\cmake\zig-toolchain.cmake" `
      "-DZIG=$env:ZIG" "-DFFMPEG_DIR=$FFmpeg" "-DPERSONA_BAISER_DIR=$BaiserDir"
  }
} finally {
  Remove-Item Env:CFLAGS, Env:CXXFLAGS -ErrorAction SilentlyContinue
}
# the kit takes every object in this folder: none left from a source that has gone
Remove-Item -LiteralPath (Join-Path $build "CMakeFiles\persona_host.dir") -Recurse -Force -ErrorAction SilentlyContinue
Invoke-Native "Building the game" { cmake --build $build --target persona allegrexrecomp }

# 2. The setup kit, and the zip of it the Setup carries
New-Item -ItemType Directory -Path $OutDir | Out-Null
$OutDir = (Resolve-Path -LiteralPath $OutDir).Path
$kit = Join-Path $OutDir "setup"
& (Join-Path $PSScriptRoot "setup-kit.ps1") -BuildDir $build -Zig $Zig -OutDir $kit
$tar = Join-Path $env:SystemRoot "System32\tar.exe"
$kitZip = Join-Path $OutDir "setup-kit.zip"
# the top-level names, not ".": tar would put "./" before every name in the zip
Invoke-Native "Zipping the setup kit" { & $tar -a -cf $kitZip -C $kit @(Get-ChildItem -LiteralPath $kit -Name) }

# 3. The launcher, portable and as the Setup
$cargoHome = if ($env:CARGO_HOME) { $env:CARGO_HOME } else { Join-Path $env:USERPROFILE ".cargo" }
$rustupHome = if ($env:RUSTUP_HOME) { $env:RUSTUP_HOME } else { Join-Path $env:USERPROFILE ".rustup" }
$launcher = Join-Path $root "launcher"
$saved = $env:CARGO_ENCODED_RUSTFLAGS
# CARGO_ENCODED_RUSTFLAGS (separated by 0x1F) keeps the spaces in this checkout's path
$env:CARGO_ENCODED_RUSTFLAGS = @(
  "-Ctarget-feature=+crt-static",
  "--remap-path-prefix=$root=persona",
  "--remap-path-prefix=$cargoHome=cargo",
  "--remap-path-prefix=$rustupHome=rustup"
) -join [char]0x1F
try {
  Push-Location $launcher
  Invoke-Native "Building the launcher" { cargo build --release --features release --target-dir target\dist }
  $env:PERSONA_SETUP_KIT = $kitZip
  Invoke-Native "Building the Setup" { cargo build --release --features installer --target-dir target\installer }
} finally {
  Pop-Location
  $env:CARGO_ENCODED_RUSTFLAGS = $saved
  Remove-Item Env:PERSONA_SETUP_KIT -ErrorAction SilentlyContinue
}
$portableExe = Join-Path $launcher "target\dist\release\Persona.exe"
$setupExe = Join-Path $OutDir "Persona-Setup.exe"
Copy-Item -LiteralPath (Join-Path $launcher "target\installer\release\Persona.exe") -Destination $setupExe
Remove-Item -LiteralPath $kitZip

# 4. Nothing of this PC in what goes out: its user name, or this checkout's, the renderer's or the profile's path,
# as ASCII or UTF-16. The Setup holds the kit compressed: the kit's own files are searched instead.
$latin1 = [Text.Encoding]::GetEncoding(28591)
$needles = @(
  @($env:USERNAME, [StringComparison]::Ordinal),
  @($root, [StringComparison]::OrdinalIgnoreCase), @((& $fwd $root), [StringComparison]::OrdinalIgnoreCase),
  @($BaiserDir, [StringComparison]::OrdinalIgnoreCase), @((& $fwd $BaiserDir), [StringComparison]::OrdinalIgnoreCase),
  @($env:USERPROFILE, [StringComparison]::OrdinalIgnoreCase), @((& $fwd $env:USERPROFILE), [StringComparison]::OrdinalIgnoreCase),
  @($Zig, [StringComparison]::OrdinalIgnoreCase), @((& $fwd $Zig), [StringComparison]::OrdinalIgnoreCase),
  @($FFmpeg, [StringComparison]::OrdinalIgnoreCase), @((& $fwd $FFmpeg), [StringComparison]::OrdinalIgnoreCase)
)
$outgoing = @(Get-ChildItem -LiteralPath $kit -Recurse -File | ForEach-Object FullName) + $portableExe + $setupExe
foreach ($file in $outgoing) {
  $text = $latin1.GetString([IO.File]::ReadAllBytes($file))
  foreach ($needle in $needles) {
    $n = $needle[0]
    foreach ($form in $n, (($n.ToCharArray() | ForEach-Object { "$_`0" }) -join '')) {
      if ($text.IndexOf($form, $needle[1]) -ge 0) { throw "$file holds '$n' (this PC's user name or a path)." }
    }
  }
}

# 5. The updater's signature and feed
try {
  $env:TAURI_SIGNING_PRIVATE_KEY_PATH = $key
  $env:TAURI_SIGNING_PRIVATE_KEY_PASSWORD = [IO.File]::ReadAllText($password).Trim()
  Invoke-Native "Signing" { cargo tauri signer sign $setupExe | Out-Null }
} finally {
  Remove-Item Env:TAURI_SIGNING_PRIVATE_KEY_PATH, Env:TAURI_SIGNING_PRIVATE_KEY_PASSWORD -ErrorAction SilentlyContinue
}
# the changelog section read at the start; hard-wrapped bullets joined into one line each
$notes = $section.Groups[1].Value.Trim()
$notes = [regex]::Replace($notes, '\r?\n[ \t]+(?![-*] )(?=\S)', ' ')
# the launcher shows these under "Version x is available": the bullets' bold headlines and a link, not the whole section
$titles = @([regex]::Matches($notes, '(?m)^- \*\*(.+?)\*\*') | ForEach-Object { $_.Groups[1].Value.Trim().TrimEnd('.') })
if ($titles.Count) { $notes = ($titles -join ', ') + ". All the changes: https://github.com/$Repo/releases/tag/v$version" }
$latest = [ordered]@{
  version   = $version
  notes     = $notes
  pub_date  = (Get-Date).ToUniversalTime().ToString("yyyy-MM-ddTHH:mm:ssZ")
  platforms = [ordered]@{
    "windows-x86_64" = [ordered]@{
      signature = [IO.File]::ReadAllText("$setupExe.sig").Trim()
      url       = "https://github.com/$Repo/releases/download/v$version/Persona-Setup.exe"
    }
  }
}
# UTF-8 without BOM: the updater's JSON parser rejects a BOM
[IO.File]::WriteAllText((Join-Path $OutDir "latest.json"), ($latest | ConvertTo-Json -Depth 5), (New-Object Text.UTF8Encoding $false))

# 6. RecompLauncher's download: the files at the top of the zip, as an installed copy has them
$portable = "Persona-$version-windows-x64.zip"
$stage = Join-Path $OutDir "portable"
New-Item -ItemType Directory -Path $stage | Out-Null
Copy-Item -LiteralPath $portableExe -Destination $stage
Copy-Item -LiteralPath (Join-Path $launcher "recomplauncher.json"), (Join-Path $root "LICENSE"), (Join-Path $launcher "THIRD-PARTY.txt") -Destination $stage
Move-Item -LiteralPath $kit -Destination $stage
Invoke-Native "Zipping the portable copy" { & $tar -a -cf (Join-Path $OutDir $portable) -C $stage @(Get-ChildItem -LiteralPath $stage -Name) }
Remove-Item -LiteralPath $stage -Recurse -Force

$files = "Persona-Setup.exe", "Persona-Setup.exe.sig", "latest.json", $portable
# not latest.json: release-unix.yml adds Linux and macOS to it, which would leave its sum stale
$sums = $files | Where-Object { $_ -ne "latest.json" } | ForEach-Object { "$((Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $OutDir $_)).Hash.ToLower())  $_" }
[IO.File]::WriteAllText((Join-Path $OutDir "SHA256SUMS.txt"), ($sums -join "`n") + "`n", (New-Object Text.UTF8Encoding $false))
foreach ($f in $files) { Write-Output ("{0,-40} {1,8:N1} MB" -f $f, ((Get-Item -LiteralPath (Join-Path $OutDir $f)).Length / 1MB)) }
Write-Output "Release v$version in $OutDir. Upload these and SHA256SUMS.txt to the GitHub release v$version."
