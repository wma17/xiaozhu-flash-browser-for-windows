param(
  [string]$ElectronVersion = "11.5.0",
  [string]$ElectronZip = "",
  [string]$FlashDll = "",
  [switch]$NoSpeedShim,
  [switch]$NoZip
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot
$AppDir = Join-Path $Root "app"
$PackageJson = Get-Content -Raw -Encoding UTF8 (Join-Path $AppDir "package.json") | ConvertFrom-Json
$AppVersion = $PackageJson.version
$BuildDir = Join-Path $Root "build"
$DistDir = Join-Path $Root "dist"
$ElectronCache = Join-Path $BuildDir "electron-v$ElectronVersion-win32-x64.zip"
$ElectronExtract = Join-Path $BuildDir "electron-v$ElectronVersion-win32-x64"
$OutDir = Join-Path $DistDir "XiaozhuFlashBrowser-Windows-v$AppVersion"
$TargetApp = Join-Path $OutDir "resources\app"
$PluginDir = Join-Path $TargetApp "plugins"
$IconPath = Join-Path $AppDir "assets\app\xiaozhu.ico"

function Assert-UnderRoot($Path, $ExpectedParent) {
  $resolvedParent = [System.IO.Path]::GetFullPath($ExpectedParent)
  $resolvedPath = [System.IO.Path]::GetFullPath($Path)
  if (-not $resolvedPath.StartsWith($resolvedParent, [System.StringComparison]::OrdinalIgnoreCase)) {
    throw "Refusing to write outside $resolvedParent`: $resolvedPath"
  }
}

New-Item -ItemType Directory -Force -Path $BuildDir, $DistDir | Out-Null

if (-not $ElectronZip) {
  $ElectronZip = $ElectronCache
  if (-not (Test-Path -LiteralPath $ElectronZip)) {
    $ElectronUrl = "https://github.com/electron/electron/releases/download/v$ElectronVersion/electron-v$ElectronVersion-win32-x64.zip"
    Write-Host "Downloading Electron $ElectronVersion from $ElectronUrl"
    Invoke-WebRequest -Uri $ElectronUrl -OutFile $ElectronZip
  }
}

if (-not (Test-Path -LiteralPath $ElectronExtract)) {
  New-Item -ItemType Directory -Force -Path $ElectronExtract | Out-Null
  Expand-Archive -LiteralPath $ElectronZip -DestinationPath $ElectronExtract -Force
}

Assert-UnderRoot $OutDir $DistDir
if (Test-Path -LiteralPath $OutDir) {
  Remove-Item -LiteralPath $OutDir -Recurse -Force
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

Copy-Item -Path (Join-Path $ElectronExtract "*") -Destination $OutDir -Recurse -Force
$ElectronExe = Join-Path $OutDir "electron.exe"
$AppExe = Join-Path $OutDir "XiaozhuFlashBrowser.exe"
if (Test-Path -LiteralPath $ElectronExe) {
  Move-Item -LiteralPath $ElectronExe -Destination $AppExe -Force
}

$Rcedit = Get-Command rcedit.exe -ErrorAction SilentlyContinue
if (-not $Rcedit) {
  $LocalRcedit = Join-Path $Root "tools\rcedit.exe"
  if (Test-Path -LiteralPath $LocalRcedit) { $Rcedit = @{ Source = $LocalRcedit } }
}
if ($Rcedit -and (Test-Path -LiteralPath $IconPath)) {
  & $Rcedit.Source $AppExe --set-icon $IconPath
  if ($LASTEXITCODE -ne 0) { Write-Warning "rcedit could not set the Windows EXE icon." }
} elseif (Test-Path -LiteralPath $IconPath) {
  Write-Warning "Runtime window icon is included, but the EXE file icon stays Electron unless rcedit.exe is available."
}

New-Item -ItemType Directory -Force -Path $TargetApp | Out-Null
Copy-Item -Path (Join-Path $AppDir "*") -Destination $TargetApp -Recurse -Force
New-Item -ItemType Directory -Force -Path $PluginDir | Out-Null

$DefaultFlashName = "pepflashplayer64_24_0_0_186.dll"
if (-not $FlashDll) {
  $Candidates = @()
  $Candidates += Get-ChildItem -LiteralPath (Join-Path $Root "app\plugins") -Filter "pepflashplayer*.dll" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty FullName
  $Candidates += Get-ChildItem -LiteralPath (Join-Path $Root "vendor") -Filter "pepflashplayer*.dll" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty FullName
  $Candidates += Get-ChildItem -LiteralPath $Root -Filter "pepflashplayer*.dll" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty FullName
  $Candidates += @(
    (Join-Path $Root "app\plugins\$DefaultFlashName"),
    (Join-Path $Root "vendor\$DefaultFlashName"),
    (Join-Path $Root $DefaultFlashName)
  )
  foreach ($Candidate in $Candidates) {
    if (Test-Path -LiteralPath $Candidate) {
      $FlashDll = $Candidate
      break
    }
  }
}

if ($FlashDll) {
  $FlashName = Split-Path -Leaf $FlashDll
  Copy-Item -LiteralPath $FlashDll -Destination (Join-Path $PluginDir $FlashName) -Force
} else {
  Write-Warning "No Windows Pepper Flash DLL was supplied. Copy a pepflashplayer*.dll into app\plugins or pass -FlashDll before using Flash games."
}

if (-not $NoSpeedShim) {
  $Shim = Join-Path $Root "app\plugins\PepperFlashPlayerSpeed.dll"
  if (-not (Test-Path -LiteralPath $Shim)) {
    try {
      & (Join-Path $PSScriptRoot "build-speed-shim-windows.ps1")
    } catch {
      Write-Warning "Could not build the Windows speed shim: $($_.Exception.Message)"
    }
  }
  if (Test-Path -LiteralPath $Shim) {
    Copy-Item -LiteralPath $Shim -Destination (Join-Path $PluginDir "PepperFlashPlayerSpeed.dll") -Force
  } else {
    Write-Warning "Speed controls will show as disabled until PepperFlashPlayerSpeed.dll is built."
  }
}

$Readme = @"
Xiaozhu Flash Browser Windows v$AppVersion

Run XiaozhuFlashBrowser.exe.

Flash requirements:
- Electron must stay below v12 because Electron 12 removed Pepper Flash support.
- Put $DefaultFlashName in resources\app\plugins for normal Flash mode.
- Put PepperFlashPlayerSpeed.dll in resources\app\plugins for live speed control.

Useful launch flags:
- --xz-no-speed-mode starts with original Flash.
- --xz-speed-mode forces the speed shim path when the shim exists.
"@
Set-Content -LiteralPath (Join-Path $OutDir "README-Windows.txt") -Encoding UTF8 -Value $Readme

if (-not $NoZip) {
  $ZipPath = Join-Path $DistDir "XiaozhuFlashBrowser-Windows-v$AppVersion-portable.zip"
  if (Test-Path -LiteralPath $ZipPath) { Remove-Item -LiteralPath $ZipPath -Force }
  Compress-Archive -Path (Join-Path $OutDir "*") -DestinationPath $ZipPath -Force
  Write-Host "Created $ZipPath"
}

Write-Host "Created $OutDir"
