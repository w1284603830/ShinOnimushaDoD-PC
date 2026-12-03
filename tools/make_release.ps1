param(
    [Parameter(Mandatory = $true)][string]$Version,   # e.g. 0.1.0
    [string]$Out = ''                                  # default: <repo>\build\release
)
# Maintainer: packs the player download (GitHub Release asset). Run after fetch_deps.ps1 and build_all.ps1 (kzvu, gs,
# tools) in a clean clone. The package holds NO game code: the runner folder must not contain generated files.
#   ShinOnimushaDoD-PC-<version>-Windows-x64.zip (the system in the name, for RecompLauncher), holding
#   ShinOnimushaDoD-PC-<version>\
#     DodLauncher.exe                 the launcher (launcher\wpf)
#     recomplauncher.json             how RecompLauncher sets the game up and starts it (from the repository's top)
#     README.txt                      notes for the player (tools\release-readme.txt)
#     python\                         embeddable CPython (python.org), runs tools\prepare_game.py
#     source\                         this repository (git archive of HEAD) plus:
#       build-id.txt                   what the game is built from (DodLauncher.exe --prepare rebuilds when it changes)
#       third_party\src\<deps>         the pinned dependencies fetch_deps.ps1 extracted
#       third_party\_downloads\ffmpeg-*.zip   FFmpeg's pinned prebuilt package (the game's CMake uses it offline)
#       build\kzvu\Release\kzvu.lib     prebuilt
#       build\pcsx2gs\Release\          pcsx2gs.dll + resources\ + shadercache_pcsx2\ (prebuilt)
#       tools\bin\ps2_recomp.exe        prebuilt
# On the player's PC the launcher runs prepare_game.py generate and build_all.ps1 -Part game / install.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$root = Split-Path $PSScriptRoot -Parent
if ($Out -eq '') { $Out = Join-Path $root 'build\release' }
$name = "ShinOnimushaDoD-PC-$Version"
$stage = Join-Path $Out $name
$runner = Join-Path $root 'third_party\src\PS2Recomp\ps2xRuntime\src\runner'
$python = @{ File = 'python-3.12.8-embed-amd64.zip'; Url = 'https://www.python.org/ftp/python/3.12.8/python-3.12.8-embed-amd64.zip' }

# 0. never package generated game code
$generated = Get-ChildItem $runner -File | Where-Object { $_.Name -match '_0x[0-9a-fA-F]+\.cpp$|^register_functions\.cpp$|^zz_|^generated\.json$' }
if ($generated) { throw "the runner holds generated game code ($($generated.Count) files): pack from a clean clone" }
foreach ($f in 'build\kzvu\Release\kzvu.lib', 'build\pcsx2gs\Release\pcsx2gs.dll', 'build\tools\ps2xRecomp\Release\ps2_recomp.exe') {
    if (-not (Test-Path (Join-Path $root $f))) { throw "missing ${f}: run build_all.ps1 first" }
}
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force $stage | Out-Null

# 1. the launcher
& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'launcher\wpf\Build.ps1') -OutputDirectory $stage
if ($LASTEXITCODE -ne 0) { throw 'launcher build failed' }

# 2. the source: tracked files of HEAD, then the dependencies and prebuilt parts
$src = Join-Path $stage 'source'
$tar = Join-Path $Out "$name-source.zip"
git -C $root archive --format=zip -o $tar HEAD
if ($LASTEXITCODE -ne 0) { throw 'git archive failed (pack from a git clone)' }
[IO.Compression.ZipFile]::ExtractToDirectory($tar, $src)
Remove-Item $tar
foreach ($d in 'raylib', 'SDL2-2.30.9', 'elfio', 'fmt', 'rabbitizer', 'toml11', 'libdwarf') {
    Copy-Item -Recurse (Join-Path $root "third_party\src\$d") (Join-Path $src "third_party\src\$d")
}
New-Item -ItemType Directory -Force (Join-Path $src 'third_party\_downloads') | Out-Null
Copy-Item (Join-Path $root 'third_party\_downloads\ffmpeg-n7.1-241205-lgpl-amd64-shared.zip') (Join-Path $src 'third_party\_downloads')
New-Item -ItemType Directory -Force (Join-Path $src 'build\kzvu\Release'), (Join-Path $src 'build\pcsx2gs\Release'), (Join-Path $src 'tools\bin') | Out-Null
Copy-Item (Join-Path $root 'build\kzvu\Release\kzvu.lib') (Join-Path $src 'build\kzvu\Release')
Copy-Item (Join-Path $root 'build\pcsx2gs\Release\pcsx2gs.dll') (Join-Path $src 'build\pcsx2gs\Release')
Copy-Item -Recurse (Join-Path $root 'build\pcsx2gs\Release\resources') (Join-Path $src 'build\pcsx2gs\Release\resources')
Copy-Item -Recurse (Join-Path $root 'build\pcsx2gs\Release\shadercache_pcsx2') (Join-Path $src 'build\pcsx2gs\Release\shadercache_pcsx2')
Copy-Item (Join-Path $root 'build\tools\ps2xRecomp\Release\ps2_recomp.exe') (Join-Path $src 'tools\bin')
# The build id: SHA-256 over HEAD's entries (mode, blob, path) of every file the game is built from, i.e. all but the
# launcher, the docs and the release tooling. A release that changes only those keeps the players' builds: RecompLauncher
# runs DodLauncher.exe --prepare after every update, and it builds again only when this id changed (Setup.Built).
$notBuilt = '^(launcher/|docs/|README|THIRD_PARTY\.md$|LICENSE$|recomplauncher\.json$|\.git|tools/(make_release\.ps1|release-readme\.txt|build_clang\.ps1|clang_profile\.cmake)$)'
$entries = @(git -C $root ls-tree -r HEAD | Where-Object { ($_ -split "`t", 2)[1] -notmatch $notBuilt })
if ($LASTEXITCODE -ne 0 -or $entries.Count -lt 100) { throw "git ls-tree HEAD failed ($($entries.Count) entries)" }
$hash = [Security.Cryptography.SHA256]::Create().ComputeHash([Text.Encoding]::UTF8.GetBytes(($entries -join "`n") + "`n"))
$buildId = -join ($hash | ForEach-Object { $_.ToString('x2') })
[IO.File]::WriteAllText((Join-Path $src 'build-id.txt'), $buildId + "`n", (New-Object Text.UTF8Encoding $false))
"build id $buildId ($($entries.Count) files)"

# 3. embeddable Python (SHA256 pinned in third_party\sources.lock.json, tools)
$dl = Join-Path $root 'third_party\_downloads'
$pz = Join-Path $dl $python.File
if (-not (Test-Path $pz)) {
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    $ProgressPreference = 'SilentlyContinue'
    Invoke-WebRequest -UseBasicParsing -Uri $python.Url -OutFile $pz
}
$sha = (Get-FileHash -LiteralPath $pz -Algorithm SHA256).Hash.ToLower()
$lock = Get-Content -Raw (Join-Path $root 'third_party\sources.lock.json') | ConvertFrom-Json
$pin = @($lock.tools | Where-Object { $_.name -eq 'Python (embeddable)' })
if (-not $pin.Count) { throw 'third_party\sources.lock.json has no "Python (embeddable)" entry in tools' }
if ($pin[0].sha256 -ne $sha) { Remove-Item $pz; throw "$($python.File): SHA256 $sha, pinned $($pin[0].sha256) (download removed)" }
[IO.Compression.ZipFile]::ExtractToDirectory($pz, (Join-Path $stage 'python'))

# 4. notes for the player (tools\release-readme.txt, UTF-8), and the zip
$utf8 = New-Object Text.UTF8Encoding $true   # with BOM: Notepad on older Windows shows Chinese correctly
$notes = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'release-readme.txt'), [Text.Encoding]::UTF8).Replace('{VERSION}', $Version)
[IO.File]::WriteAllText((Join-Path $stage 'README.txt'), $notes.Replace("`r`n", "`n").Replace("`n", "`r`n"), $utf8)
Copy-Item (Join-Path $root 'recomplauncher.json') $stage   # next to DodLauncher.exe, where RecompLauncher reads it
$zip = Join-Path $Out "$name-Windows-x64.zip"
if (Test-Path $zip) { Remove-Item $zip }
# entry names with '/' (ZipFile.CreateFromDirectory writes '\' under Windows PowerShell, which other unzip tools
# take as part of the file name)
$fs = [IO.File]::Open($zip, [IO.FileMode]::CreateNew)
$archive = New-Object IO.Compression.ZipArchive($fs, [IO.Compression.ZipArchiveMode]::Create)
try {
    foreach ($f in Get-ChildItem -Recurse -File $stage) {
        $entry = $name + '/' + $f.FullName.Substring($stage.Length + 1).Replace('\', '/')
        [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $f.FullName, $entry, [IO.Compression.CompressionLevel]::Optimal) | Out-Null
    }
} finally { $archive.Dispose(); $fs.Dispose() }
"release: $zip ($([int]((Get-Item $zip).Length / 1MB)) MB)"
