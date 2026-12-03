param(
    [ValidateSet('all', 'kzvu', 'gs', 'tools', 'game', 'install')][string]$Part = 'all',
    [string]$BuildDir = '',          # default: <this folder>\build
    [string]$Dist = '',              # default: <this folder>\dist (where -Part install / all puts the game)
    [int]$Jobs = 0,                  # parallel compiler processes (default: all logical processors)
    [string]$Exe = ''                # -Part install: the game exe to install (default: the one -Part game built)
)
# Builds Shin Onimusha: Dawn of Dreams PC from this folder (fetch_deps.ps1 first in a fresh clone).
#   kzvu    kzvu.lib (PCSX2's microVU, linked into the game)
#   gs      pcsx2gs.dll + resources\ (PCSX2's hardware GS)
#   tools   ps2_recomp.exe (turns the game's ELF into C++)
#   game    the game itself: needs the generated code, so run tools\prepare_game.py generate <your disc> first
#   install copies the game, the GS DLL and the DLLs they need into dist\
#   all     kzvu, gs, tools; then game + install when the generated code is present
# Needs Visual Studio 2022 or its Build Tools (workload "Desktop development with C++", which brings CMake).
# Run in PowerShell (Git Bash rewrites /DWIN32-style flags into paths):
#   powershell -NoProfile -ExecutionPolicy Bypass -File build_all.ps1
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
if ($BuildDir -eq '') { $BuildDir = Join-Path $root 'build' }
if ($Dist -eq '') { $Dist = Join-Path $root 'dist' }
$BuildDir = [IO.Path]::GetFullPath($BuildDir)
$Dist = [IO.Path]::GetFullPath($Dist)
$src = Join-Path $root 'third_party\src'
$dl = Join-Path $root 'third_party\_downloads'
$runner = Join-Path $src 'PS2Recomp\ps2xRuntime\src\runner'
if ($Jobs -le 0) { $Jobs = [Environment]::ProcessorCount }

# CMake: on PATH, else the copy inside Visual Studio / Build Tools (any edition, found with vswhere)
$cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (-not $cmake) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        foreach ($vs in & $vswhere -products * -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath) {
            $c = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
            if (Test-Path $c) { $cmake = $c; break }
        }
    }
}
if (-not $cmake) { throw 'CMake not found: install Visual Studio 2022 Build Tools with "Desktop development with C++"' }
$gen = @('-G', 'Visual Studio 17 2022', '-A', 'x64')

# The game (about 59,000 generated files) builds with Ninja, which comes with the C++ CMake tools and keeps every core
# busy (MSBuild's /MP does not). Ninja needs the compiler environment (vcvars64.bat).
function Use-VsDevEnv {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path $vswhere)) { return $null }
    $vs = & $vswhere -products * -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1
    if (-not $vs) { return $null }
    $ninja = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
    $bat = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
    if (-not (Test-Path $ninja) -or -not (Test-Path $bat)) { return $null }
    cmd /c "call `"$bat`" >nul 2>&1 && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process') }
    }
    if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) { return $null }
    return $ninja
}

function Step([string]$name, [string[]]$configure, [string[]]$targets) {
    $log = Join-Path $BuildDir "$name.log"
    "STEP $name -> $log"
    $ErrorActionPreference = 'Continue'   # a native command's stderr line must not stop the script
    # CMake 3.31 (Visual Studio's) crashes (0xC0000409) configuring a build folder with a non-ASCII path while the
    # working directory has one too, e.g. a game folder with a Chinese name: every path here is absolute, so run it
    # from the Windows folder
    Push-Location -LiteralPath $env:SystemRoot
    try {
    & $cmake @configure 2>&1 | ForEach-Object { "$_" } | Out-File -Encoding utf8 $log
    if ($LASTEXITCODE -ne 0) {
        $ErrorActionPreference = 'Stop'; Get-Content $log -Tail 30
        throw "$name configure failed (exit $LASTEXITCODE, log: $log)"
    }
    foreach ($t in $targets) {
        # progress for the launcher: one line per finished project / every 50 compiled files
        $n = 0
        & $cmake --build (Join-Path $BuildDir $name) --config Release --target $t --parallel $Jobs 2>&1 | ForEach-Object {
            $line = "$_"
            $line | Out-File -Append -Encoding utf8 $log
            if ($line -match '^\[(\d+)/(\d+)\] ') {   # Ninja: [done/total]
                if ([int]$matches[1] % 20 -eq 0 -or $matches[1] -eq $matches[2]) { "  progress $($matches[1])/$($matches[2])" }
            }
            elseif ($line -match '\.(cpp|c|cc|cxx)$' -and $line -notmatch '[\\/]') { $n++; if ($n % 50 -eq 0) { "  compiled $n files" } }
            elseif ($line -match '-> .*\.(exe|dll|lib)$') { "  $($line.Trim())" }
        }
        if ($LASTEXITCODE -ne 0) {
            $ErrorActionPreference = 'Stop'
            Get-Content $log | Select-String -Pattern ': (fatal )?error ' | Select-Object -First 20 | ForEach-Object { $_.Line }
            throw "$name target $t failed (log: $log)"
        }
    }
    } finally { Pop-Location }
    $ErrorActionPreference = 'Stop'
    "  ok"
}

New-Item -ItemType Directory -Force $BuildDir | Out-Null
$kzvuLib = Join-Path $BuildDir 'kzvu\Release\kzvu.lib'
$generated = Test-Path (Join-Path $runner 'generated.json')

$missing = @()
if (($Part -in 'all', 'kzvu') -and -not (Test-Path (Join-Path $dl 'pcsx2_646df006a4\pcsx2'))) { $missing += 'pcsx2_646df006a4' }
if ($Part -in 'all', 'tools') {
    $missing += @('elfio', 'fmt', 'rabbitizer', 'toml11', 'libdwarf') | Where-Object { -not (Test-Path (Join-Path $src $_)) }
}
if (($Part -in 'all', 'game') -and -not (Test-Path (Join-Path $src 'raylib'))) { $missing += 'raylib' }
if ($missing) { throw "missing dependencies ($($missing -join ', ')): run fetch_deps.ps1 first" }

if ($Part -in 'all', 'kzvu') {
    Step 'kzvu' (@('-S', (Join-Path $src 'kzvu'), '-B', (Join-Path $BuildDir 'kzvu')) + $gen +
        @("-DKZVU_PCSX2_DIR=$(Join-Path $dl 'pcsx2_646df006a4')", '-DKZVU_BUILD_TEST=OFF')) @('kzvu')
}
if ($Part -in 'all', 'gs') {
    Step 'pcsx2gs' (@('-S', (Join-Path $src 'pcsx2gs\pcsx2-gs'), '-B', (Join-Path $BuildDir 'pcsx2gs')) + $gen) @('pcsx2gs')
}
$fc = @('RAYLIB=raylib', 'ELFIO=elfio', 'TOML11=toml11', 'FMT=fmt', 'LIBDWARF=libdwarf', 'RABBITIZER=rabbitizer') |
    ForEach-Object { $k, $v = $_ -split '='; "-DFETCHCONTENT_SOURCE_DIR_$k=$(Join-Path $src $v)" }
$common = @('-DPS2X_BUILD_ANALYZER=OFF', '-DPS2X_BUILD_TEST=OFF', '-DPS2X_BUILD_STUDIO=OFF', '-DPS2X_ENABLE_SCCACHE=OFF',
            '-DPS2X_ENABLE_DEBUG_UI=OFF', '-DPS2X_ENABLE_AGRESSIVE_LOGS=OFF', '-DFETCHCONTENT_FULLY_DISCONNECTED=ON',
            '-DCMAKE_CXX_FLAGS=/DWIN32 /D_WINDOWS /EHsc /MP /bigobj /utf-8', '-DCMAKE_C_FLAGS=/DWIN32 /D_WINDOWS /MP /utf-8')
if ($Part -in 'all', 'tools') {
    Step 'tools' (@('-S', (Join-Path $src 'PS2Recomp'), '-B', (Join-Path $BuildDir 'tools')) + $gen + $common + $fc +
        @('-DPS2X_BUILD_RECOMP=ON', '-DPS2X_BUILD_RUNTIME=OFF')) @('ps2_recomp')
}
if ($Part -eq 'all' -and -not $generated) {
    ''
    'The engine and ps2_recomp are built. Next, generate the game code from your disc and build the game:'
    '  python -I tools\prepare_game.py generate <disc 1 image>'
    '  powershell -NoProfile -ExecutionPolicy Bypass -File build_all.ps1 -Part game'
    return
}
if ($Part -in 'all', 'game') {
    if (-not $generated) { throw 'no generated code: run python -I tools\prepare_game.py generate <disc 1 image> first' }
    if (-not (Test-Path $kzvuLib)) { throw "kzvu.lib not found at $kzvuLib (build_all.ps1 -Part kzvu)" }
    $ffmpeg = Join-Path $dl 'ffmpeg-n7.1-241205-lgpl-amd64-shared.zip'
    $gameDir = Join-Path $BuildDir 'game'
    # link.exe reads Ninja's response file in the ANSI code page, so a library under a non-ASCII path (a game folder
    # with a Chinese name) is copied into the build folder, where CMake names it by a relative path
    $kzvuLink = Join-Path $gameDir 'kzvu\kzvu.lib'
    New-Item -ItemType Directory -Force (Split-Path $kzvuLink) | Out-Null
    Copy-Item -Force $kzvuLib $kzvuLink
    $game = @('-DPS2X_BUILD_RECOMP=OFF', '-DPS2X_BUILD_RUNTIME=ON', '-DPS2X_ENABLE_FFMPEG=ON', "-DDOD_KZVU_LIB=$kzvuLink")
    if (Test-Path $ffmpeg) { $game += "-DPS2X_FFMPEG_ARCHIVE=$ffmpeg" }
    $gameGen = $gen; $gameCommon = $common
    $ninja = Use-VsDevEnv
    if ($ninja) {
        # Multi-config like the Visual Studio generator, so the game gets exactly the same flags (the runtime's
        # CMakeLists switches on extra optimisations such as /arch:AVX2, /fp:fast and LTCG only when CMAKE_BUILD_TYPE is
        # Release, which a multi-config generator never sets). Ninja runs one compiler per file (-j), so no /MP.
        $gameGen = @('-G', 'Ninja Multi-Config', "-DCMAKE_MAKE_PROGRAM=$ninja")
        $gameCommon = $common | ForEach-Object { $_ -replace ' /MP', '' }
    } else { '  Ninja not found: using the Visual Studio generator (slower)' }
    $cache = Join-Path $gameDir 'CMakeCache.txt'
    if (Test-Path $cache) {
        $wanted = if ($ninja) { 'Ninja Multi-Config' } else { 'Visual Studio 17 2022' }
        $had = (Select-String -Path $cache -Pattern '^CMAKE_GENERATOR:INTERNAL=(.*)$' | Select-Object -First 1).Matches.Groups[1].Value
        if ($had -and $had -ne $wanted) {   # a build folder made by the other generator cannot be reused
            Remove-Item -Force $cache; Remove-Item -Recurse -Force (Join-Path $gameDir 'CMakeFiles') -ErrorAction SilentlyContinue
        }
    }
    Step 'game' (@('-S', (Join-Path $src 'PS2Recomp'), '-B', $gameDir) + $gameGen + $gameCommon + $fc + $game) @('ps2EntryRunner')
}
if ($Part -in 'all', 'install') {
    # ($gameExe, not $exe: PowerShell names ignore case, so $exe would be the [string] parameter $Exe)
    if ($Exe -ne '') { $gameExe = Get-Item -LiteralPath $Exe }   # e.g. tools\build_clang.ps1's build
    else { $gameExe = Get-ChildItem -Recurse -Filter ps2EntryRunner.exe (Join-Path $BuildDir 'game') -ErrorAction SilentlyContinue | Select-Object -First 1 }
    $gs = Join-Path $BuildDir 'pcsx2gs\Release\pcsx2gs.dll'
    if (-not $gameExe) { throw 'the game is not built (build_all.ps1 -Part game)' }
    if (-not (Test-Path $gs)) { throw 'pcsx2gs.dll is not built (build_all.ps1 -Part gs)' }
    "STEP install -> $Dist"
    New-Item -ItemType Directory -Force $Dist | Out-Null
    Copy-Item -Force $gameExe.FullName (Join-Path $Dist 'dod.exe')
    Get-ChildItem $gameExe.DirectoryName -Filter *.dll | Copy-Item -Force -Destination $Dist   # FFmpeg (copied there by the build)
    Copy-Item -Force $gs $Dist
    Copy-Item -Recurse -Force (Join-Path $BuildDir 'pcsx2gs\Release\resources') $Dist
    # the licenses of the FFmpeg DLLs (and the libraries in them) travel with the DLLs
    $lic = Join-Path $root 'docs\licenses\ffmpeg-package'
    if (Test-Path $lic) {
        New-Item -ItemType Directory -Force (Join-Path $Dist 'licenses') | Out-Null
        Copy-Item -Recurse -Force $lic (Join-Path $Dist 'licenses')
    }
    # the shader cache grows while playing: seed it only when the game folder has none
    $cacheSeed = Join-Path $BuildDir 'pcsx2gs\Release\shadercache_pcsx2'
    $cacheDist = Join-Path $Dist 'shadercache_pcsx2'
    if ((Test-Path $cacheSeed) -and -not (Test-Path (Join-Path $cacheDist 'd3d_shaders_sm50.bin'))) {
        New-Item -ItemType Directory -Force $cacheDist | Out-Null
        Copy-Item -Force (Join-Path $cacheSeed '*') $cacheDist
    }
    $sdl = Join-Path $src 'SDL2-2.30.9\lib\x64\SDL2.dll'
    if (Test-Path $sdl) { Copy-Item -Force $sdl $Dist } else { '  SDL2.dll not found: gamepads fall back to raylib (fetch_deps.ps1 brings SDL2)' }
    "  ok: $(Join-Path $Dist 'dod.exe')"
}
