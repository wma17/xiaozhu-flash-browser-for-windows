param(
  [string]$Configuration = "Release"
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot
$Source = Join-Path $Root "app\ppapi_speed_shim_win.c"
$PluginDir = Join-Path $Root "app\plugins"
$BuildDir = Join-Path $Root "build\win-shim"
$Out = Join-Path $PluginDir "PepperFlashPlayerSpeed.dll"

New-Item -ItemType Directory -Force -Path $PluginDir | Out-Null
New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null

$cl = Get-Command cl.exe -ErrorAction SilentlyContinue
if ($cl) {
  Push-Location $Root
  try {
    $Obj = Join-Path $BuildDir "ppapi_speed_shim_win.obj"
    $Lib = Join-Path $BuildDir "PepperFlashPlayerSpeed.lib"
    $Pdb = Join-Path $BuildDir "PepperFlashPlayerSpeed.pdb"
    & cl.exe /nologo /LD /O2 /W3 /D_CRT_SECURE_NO_WARNINGS /Fo:$Obj /Fe:$Out $Source /link /NOLOGO /MACHINE:X64 /IMPLIB:$Lib /PDB:$Pdb
    if ($LASTEXITCODE -ne 0) { throw "cl.exe failed with exit code $LASTEXITCODE" }
  } finally {
    Pop-Location
  }
  Write-Host "Built $Out"
  exit 0
}

$gcc = Get-Command gcc.exe -ErrorAction SilentlyContinue
if ($gcc) {
  & gcc.exe -shared -O2 -Wall -D_CRT_SECURE_NO_WARNINGS -o $Out $Source
  if ($LASTEXITCODE -ne 0) { throw "gcc.exe failed with exit code $LASTEXITCODE" }
  Write-Host "Built $Out"
  exit 0
}

throw "No Windows C compiler found. Install Visual Studio Build Tools, open 'x64 Native Tools Command Prompt for VS', then run this script again."
