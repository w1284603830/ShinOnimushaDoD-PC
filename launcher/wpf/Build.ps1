param([string]$OutputDirectory=$PSScriptRoot)
# Builds DodLauncher.exe with the C# compiler of .NET Framework 4.8 (part of Windows): no SDK needed.
#   powershell -NoProfile -ExecutionPolicy Bypass -File launcher\wpf\Build.ps1 [-OutputDirectory dist]
$ErrorActionPreference='Stop'
Set-Location -LiteralPath $PSScriptRoot
$compiler="$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
$wpf="$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\WPF"
$out=[IO.Path]::GetFullPath($OutputDirectory)
[IO.Directory]::CreateDirectory($out) | Out-Null
$compileArgs=@('/nologo','/codepage:65001','/target:winexe','/platform:anycpu','/optimize+','/r:System.Core.dll','/r:System.Xaml.dll','/r:System.Web.Extensions.dll','/r:System.Windows.Forms.dll','/r:System.Drawing.dll','/r:System.IO.Compression.dll','/r:System.IO.Compression.FileSystem.dll',"/r:$wpf\WindowsBase.dll","/r:$wpf\PresentationCore.dll","/r:$wpf\PresentationFramework.dll",'/win32manifest:app.manifest','/win32icon:game.ico','/resource:Controls.xaml,Controls.xaml','/resource:../Assets/dod-logo.png,dod-logo.png','/resource:localized-texture-hashes.txt,DodLauncher.LocalizedTextureHashes',"/out:$out\DodLauncher.exe",'Shell.cs','Effects.cs','Pages.cs','Flow.cs','Gamepad.cs','Core.cs','ContentImport.cs','Model.cs','Setup.cs','ProductionChecks.cs','SelfTest.cs','Headless.cs')
& $compiler @compileArgs
if($LASTEXITCODE -ne 0){throw 'Launcher build failed'}
