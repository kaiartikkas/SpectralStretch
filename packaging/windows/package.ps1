# (task 25) Package the Windows MSVC x64 build from the CMake artefacts tree:
#   dist\SpectralStretch-<version>-windows-x64.zip
#     SpectralStretch.vst3\...        (drop into %COMMONPROGRAMFILES%\VST3\)
#     SpectralStretch.exe             (standalone)
#   dist\SpectralStretch-<version>-windows-x64-setup.exe   (unsigned Inno Setup installer)
#
# No code signing is performed (user decision: no signing secrets). Windows SmartScreen
# shows its "unknown publisher" warning for the installer and the executables.
#
# Usage: packaging\windows\package.ps1 [-BuildDir build] [-Config Release] [-OutDir dist] [-Version 7.0.0]
param(
    [string]$BuildDir = "build",
    [string]$Config = "Release",
    [string]$OutDir = "dist",
    [string]$Version = "7.0.0"
)

$ErrorActionPreference = "Stop"

$art = Join-Path $BuildDir "SpectralStretch_artefacts/$Config"
$vst3 = Join-Path $art "VST3/SpectralStretch.vst3"
$exe  = Join-Path $art "Standalone/SpectralStretch.exe"

if (!(Test-Path $vst3)) { throw "VST3 bundle not found: $vst3" }
if (!(Test-Path $exe))  { throw "Standalone executable not found: $exe" }

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
# Inno Setup resolves a relative -DStageDir/-DOutDir against the .iss file's own
# directory, not the caller's CWD, so pass absolute paths (CI runs from the repo root).
$OutDir = (Resolve-Path $OutDir).Path

$stage = Join-Path $OutDir "stage"
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force -Path $stage | Out-Null
Copy-Item -Recurse $vst3 (Join-Path $stage "SpectralStretch.vst3")
Copy-Item $exe (Join-Path $stage "SpectralStretch.exe")

$zip = Join-Path $OutDir "SpectralStretch-$Version-windows-x64.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zip
Write-Host "created $zip"

# Inno Setup ships on the GitHub Windows runners (iscc on PATH); fall back to the default
# install location for local runs.
$iscc = (Get-Command iscc.exe -ErrorAction SilentlyContinue).Source
if (-not $iscc) { $iscc = "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe" }
if ((-not $iscc) -or (-not (Test-Path $iscc))) {
    throw "Inno Setup compiler (iscc.exe) not found; install Inno Setup 6"
}

$iss = Join-Path $PSScriptRoot "installer.iss"
& $iscc "/DStageDir=$stage" "/DOutDir=$OutDir" "/DAppVersion=$Version" $iss
if ($LASTEXITCODE -ne 0) { throw "iscc failed with exit code $LASTEXITCODE" }
Write-Host "created $(Join-Path $OutDir "SpectralStretch-$Version-windows-x64-setup.exe") (unsigned)"
