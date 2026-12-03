param(
    [ValidateSet('plain', 'generate', 'use')][string]$Mode = 'plain',
    [string]$ProfileData = '',   # -Mode use: the game folder the instrumented build ran in (its dod-*.profraw are merged),
                             # or a merged .profdata
    [string]$Llvm = '',      # folder with clang-cl.exe (default: C:\Program Files\LLVM\bin, else Visual Studio's LLVM)
    [string]$Dist = '',      # where to install the game (default: <this folder>\dist)
    [int]$Jobs = 0
)
# Optional: builds the game with clang-cl + lld-link instead of MSVC, optionally with profile-guided optimisation (PGO).
# The official build (build_all.ps1, the launcher) stays MSVC; this is for players who want to try a faster build.
#   plain     clang-cl build
#   generate  instrumented build: play it, quit the game normally, and it writes dod-*.profraw next to dod.exe
#   use       PGO build from the merged profile
# Needs the generated code (tools\prepare_game.py generate), kzvu.lib and pcsx2gs.dll (build_all.ps1), Visual Studio
# 2022 / Build Tools (C++ workload; headers, libraries, CMake, Ninja) and LLVM 19 or newer (clang-cl, lld-link, llvm-lib;
# llvm-profdata for PGO). See README.md, "Optional: clang-cl / PGO build".
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
if ($Dist -eq '') { $Dist = Join-Path $root 'dist' }
$Dist = [IO.Path]::GetFullPath($Dist)
if ($Jobs -le 0) { $Jobs = [Environment]::ProcessorCount }
$src = Join-Path $root 'third_party\src'
$dl = Join-Path $root 'third_party\_downloads'
$buildDir = Join-Path $root 'build'
if (-not (Test-Path (Join-Path $src 'PS2Recomp\ps2xRuntime\src\runner\generated.json'))) {
    throw 'no generated code: run python -I tools\prepare_game.py generate <disc 1 image> first'
}
$kzvuLib = Join-Path $buildDir 'kzvu\Release\kzvu.lib'
if (-not (Test-Path $kzvuLib)) { throw "kzvu.lib not found at $kzvuLib (build_all.ps1 -Part kzvu)" }

# LLVM
$candidates = @()
if ($Llvm -ne '') { $candidates += $Llvm }
$candidates += Join-Path $env:ProgramFiles 'LLVM\bin'
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = $null
if (Test-Path $vswhere) {
    $vs = & $vswhere -products * -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1
    if ($vs) { $candidates += Join-Path $vs 'VC\Tools\Llvm\x64\bin' }
}
$llvmBin = $candidates | Where-Object { Test-Path (Join-Path $_ 'clang-cl.exe') } | Select-Object -First 1
if (-not $llvmBin) { throw "clang-cl.exe not found (looked in: $($candidates -join '; ')); install LLVM or pass -Llvm <folder>" }
foreach ($t in 'lld-link.exe', 'llvm-lib.exe') { if (-not (Test-Path (Join-Path $llvmBin $t))) { throw "$t not found next to clang-cl.exe in $llvmBin" } }
"LLVM: $llvmBin"

# Visual Studio: CMake, Ninja and the compiler environment (headers, libraries, rc.exe)
if (-not $vs) { throw 'Visual Studio 2022 / Build Tools with the C++ workload not found' }
$cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$ninja = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
$bat = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
foreach ($p in $cmake, $ninja, $bat) { if (-not (Test-Path $p)) { throw "not found: $p (C++ CMake tools for Windows)" } }
cmd /c "call `"$bat`" >nul 2>&1 && set" | ForEach-Object {
    if ($_ -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process') }
}

# The build folder. Ninja runs every command inside it, so the profile files are named relative to it: no spaces or
# non-ASCII characters in compiler flags, wherever this folder is.
$tree = Join-Path $buildDir $(if ($Mode -eq 'generate') { 'game-clang-gen' } else { 'game-clang' })
New-Item -ItemType Directory -Force (Join-Path $tree 'kzvu') | Out-Null
Copy-Item -Force $kzvuLib (Join-Path $tree 'kzvu\kzvu.lib')   # (link response files: see build_all.ps1)
$extra = ''; $linkExtra = ''; $profileUse = ''
switch ($Mode) {
    'generate' {
        $rt = Get-ChildItem (Join-Path (Split-Path $llvmBin -Parent) 'lib\clang') -Recurse -Filter 'clang_rt.profile-x86_64.lib' -ErrorAction SilentlyContinue | Select-Object -First 1
        if (-not $rt) { throw "clang_rt.profile-x86_64.lib not found under $(Split-Path $llvmBin -Parent)\lib\clang" }
        Copy-Item -Force $rt.FullName (Join-Path $tree 'clang_rt.profile-x86_64.lib')
        # %m: every run of this dod.exe merges into the same file (in the folder the game runs in)
        $extra = '-fprofile-instr-generate=dod-%m.profraw -DDOD_PGO_GENERATE'
        $linkExtra = 'clang_rt.profile-x86_64.lib'
    }
    'use' {
        if ($ProfileData -eq '') { $ProfileData = $Dist }
        if (-not (Test-Path -LiteralPath $ProfileData)) { throw "-ProfileData: $ProfileData not found" }
        $merged = Join-Path $tree 'dod.profdata'
        if ((Get-Item -LiteralPath $ProfileData).PSIsContainer) {
            $raw = @(Get-ChildItem -LiteralPath $ProfileData -Filter '*.profraw' | ForEach-Object { $_.FullName })
            if (-not $raw.Count) { throw "no .profraw files in ${ProfileData}: run the -Mode generate build there and quit the game normally" }
            $profdata = Join-Path $llvmBin 'llvm-profdata.exe'
            if (-not (Test-Path $profdata)) { throw "llvm-profdata.exe not found in $llvmBin" }
            "merging $($raw.Count) profile file(s) from $ProfileData"
            & $profdata merge -o $merged @raw
            if ($LASTEXITCODE -ne 0) { throw 'llvm-profdata merge failed' }
        } else { Copy-Item -Force -LiteralPath $ProfileData $merged }
        $profileUse = 'dod.profdata'   # (added to the game's targets only: see clang_profile.cmake)
    }
}

# Same options as build_all.ps1's game, no build type (PS2Recomp's ReleaseMode.cmake would add /arch:AVX2 /fp:fast
# /GL for "Release"), clang-cl needs SSE4.1 switched on for the intrinsics the runtime uses (its baseline CPU).
$ffmpeg = Join-Path $dl 'ffmpeg-n7.1-241205-lgpl-amd64-shared.zip'
$fc = @('RAYLIB=raylib', 'ELFIO=elfio', 'TOML11=toml11', 'FMT=fmt', 'LIBDWARF=libdwarf', 'RABBITIZER=rabbitizer') |
    ForEach-Object { $k, $v = $_ -split '='; "-DFETCHCONTENT_SOURCE_DIR_$k=$(Join-Path $src $v)" }
$configure = @('-S', (Join-Path $src 'PS2Recomp'), '-B', $tree, '-G', 'Ninja', "-DCMAKE_MAKE_PROGRAM=$ninja", '-DCMAKE_BUILD_TYPE=',
    "-DCMAKE_C_COMPILER=$llvmBin\clang-cl.exe", "-DCMAKE_CXX_COMPILER=$llvmBin\clang-cl.exe",
    "-DCMAKE_LINKER=$llvmBin\lld-link.exe", "-DCMAKE_AR=$llvmBin\llvm-lib.exe",
    '-DPS2X_BUILD_RECOMP=OFF', '-DPS2X_BUILD_RUNTIME=ON', '-DPS2X_BUILD_ANALYZER=OFF', '-DPS2X_BUILD_TEST=OFF',
    '-DPS2X_BUILD_STUDIO=OFF', '-DPS2X_ENABLE_SCCACHE=OFF', '-DPS2X_ENABLE_DEBUG_UI=OFF', '-DPS2X_ENABLE_AGRESSIVE_LOGS=OFF',
    '-DPS2X_ENABLE_FFMPEG=ON', '-DFETCHCONTENT_FULLY_DISCONNECTED=ON', "-DDOD_KZVU_LIB=$(Join-Path $tree 'kzvu\kzvu.lib')",
    "-DCMAKE_CXX_FLAGS=/DWIN32 /D_WINDOWS /EHsc /bigobj /utf-8 /O2 /DNDEBUG -msse4.1 -Wno-everything $extra",
    "-DCMAKE_C_FLAGS=/DWIN32 /D_WINDOWS /utf-8 /O2 /DNDEBUG -msse4.1 -Wno-everything $extra",
    '-DCMAKE_CXX_FLAGS_RELEASE=', '-DCMAKE_C_FLAGS_RELEASE=', "-DCMAKE_EXE_LINKER_FLAGS=$linkExtra",
    "-DCMAKE_PROJECT_PS2RetroX_INCLUDE=$(Join-Path $PSScriptRoot 'clang_profile.cmake')", "-DDOD_PROFILE_USE=$profileUse") + $fc
if (Test-Path $ffmpeg) { $configure += "-DPS2X_FFMPEG_ARCHIVE=$ffmpeg" }

$log = Join-Path $buildDir "game-clang-$Mode.log"
"STEP clang ($Mode) -> $log"
$ErrorActionPreference = 'Continue'
Push-Location -LiteralPath $env:SystemRoot   # (CMake and non-ASCII working folders: see build_all.ps1)
try {
    & $cmake @configure 2>&1 | ForEach-Object { "$_" } | Out-File -Encoding utf8 $log
    if ($LASTEXITCODE -ne 0) { Get-Content $log -Tail 30; throw "configure failed (exit $LASTEXITCODE, log: $log)" }
    & $cmake --build $tree --target ps2EntryRunner --parallel $Jobs 2>&1 | ForEach-Object {
        $line = "$_"
        $line | Out-File -Append -Encoding utf8 $log
        if ($line -match '^\[(\d+)/(\d+)\] ') {
            if ([int]$matches[1] % 20 -eq 0 -or $matches[1] -eq $matches[2]) { "  progress $($matches[1])/$($matches[2])" }
        }
    }
    if ($LASTEXITCODE -ne 0) {
        Get-Content $log | Select-String -Pattern 'error' | Select-Object -First 20 | ForEach-Object { $_.Line }
        throw "build failed (log: $log)"
    }
} finally { Pop-Location }
$ErrorActionPreference = 'Stop'

$exe = Join-Path $tree 'ps2xRuntime\ps2EntryRunner.exe'
& (Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe') -NoProfile -ExecutionPolicy Bypass `
    -File (Join-Path $root 'build_all.ps1') -Part install -Exe $exe -Dist $Dist
if ($LASTEXITCODE -ne 0) { throw 'install failed' }
switch ($Mode) {
    'generate' { "Instrumented game in $Dist (slower than usual). Play it for a while (fights, story scenes, menus),"
                 'quit normally (it then writes dod-*.profraw next to dod.exe), and build the PGO game:'
                 "  powershell -NoProfile -ExecutionPolicy Bypass -File tools\build_clang.ps1 -Mode use -Dist `"$Dist`"" }
    'use' { "PGO build installed in $Dist" }
    default { "clang-cl build installed in $Dist" }
}
