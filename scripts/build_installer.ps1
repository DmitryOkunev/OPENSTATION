# Windows build: python 3.9+ with PyInstaller, .NET Framework 4.x.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$stage = Join-Path $root 'build\installer'
$out = Join-Path $root 'dist'
New-Item -ItemType Directory -Force -Path $stage,$out | Out-Null
$engine = Join-Path $stage 'engine'
$sfStage = Join-Path $stage 'service_flash_data'
if (Test-Path $sfStage) { Remove-Item -Recurse -Force $sfStage }
New-Item -ItemType Directory -Force -Path $sfStage | Out-Null
& robocopy (Join-Path $root 'service_flash') $sfStage /E /XD tests __pycache__ /XF *.pyc *.pyo /NFL /NDL /NJH /NJS /NC /NS /NP | Out-Null
if ($LASTEXITCODE -ge 8) { throw "Failed to stage service_flash assets (robocopy exit $LASTEXITCODE)" }
& python -m PyInstaller --noconfirm --clean --onefile --console --name OpenStationEngine --distpath $engine --workpath (Join-Path $stage 'temp') --specpath $stage --add-data "$sfStage;." --add-data "$(Join-Path $root 'assets\alice\cacert.pem');tls" (Join-Path $root 'service_flash\flash_service.py')
if ($LASTEXITCODE -ne 0) { throw 'Engine build failed' }
$net = 'C:\Windows\Microsoft.NET\Framework64\v4.0.30319'
$wpf = Join-Path $net 'WPF'
$distExe = Join-Path $out 'OpenStationFlasher.exe'
$rootExe = Join-Path $root 'OpenStationFlasher.exe'
& "$net\csc.exe" /nologo /target:winexe /optimize+ /codepage:65001 "/win32icon:$(Join-Path $root 'assets\openstation.ico')" "/out:$distExe" "/resource:$(Join-Path $engine 'OpenStationEngine.exe'),OpenStationEngine" "/resource:$(Join-Path $root 'installer\checkpass.exe'),CheckPass" "/resource:$(Join-Path $root 'assets\openstation-avatar-256.png'),BrandAvatar" "/r:$wpf\PresentationCore.dll" "/r:$wpf\PresentationFramework.dll" "/r:$wpf\WindowsBase.dll" "/r:$net\System.Xaml.dll" "/r:$net\System.Management.dll" "/r:$net\System.dll" "/r:$net\System.Core.dll" "/r:$net\System.IO.Compression.dll" "/r:$net\System.IO.Compression.FileSystem.dll" (Join-Path $root 'src_flasher\OpenStationFlasher.cs')
if ($LASTEXITCODE -ne 0) { throw 'UI build failed' }
Copy-Item -Force $distExe $rootExe
$item = Get-Item $rootExe
Write-Host "Successfully built full OpenStationFlasher.exe ($($item.Length) bytes) with embedded OpenStationEngine + CheckPass" -ForegroundColor Green
