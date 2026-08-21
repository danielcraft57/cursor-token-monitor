$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$exe = Join-Path $root 'build\cursor-token-monitor.exe'
$ico = Join-Path $root 'assets\icon.ico'

if (-not (Test-Path $exe)) {
  throw "Executable introuvable: $exe"
}
if (-not (Test-Path $ico)) {
  throw "Icone introuvable: $ico"
}

function New-ClassicShortcut([string]$lnkPath, [string]$target, [string]$icon) {
  $dir = Split-Path $lnkPath
  if (-not (Test-Path $dir)) {
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
  }
  $shell = New-Object -ComObject WScript.Shell
  $s = $shell.CreateShortcut($lnkPath)
  $s.TargetPath = $target
  $s.WorkingDirectory = Split-Path $target
  $s.WindowStyle = 1
  $s.Description = 'Cursor Token Monitor'
  $s.IconLocation = "$icon,0"
  $s.Save()
  Write-Output $lnkPath
}

$desktop = [Environment]::GetFolderPath('Desktop')
$startMenu = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs'

# Nettoie les anciens fichiers jetes sur le bureau
@(
  (Join-Path $desktop 'Cursor Token Monitor.svg'),
  (Join-Path $desktop 'favicon.png'),
  (Join-Path $desktop 'favicon.ico'),
  (Join-Path $desktop 'favicon.svg')
) | ForEach-Object {
  if (Test-Path $_) { Remove-Item $_ -Force }
}

New-ClassicShortcut (Join-Path $desktop 'Cursor Token Monitor.lnk') $exe $ico | Out-Null
New-ClassicShortcut (Join-Path $startMenu 'Cursor Token Monitor.lnk') $exe $ico | Out-Null

Write-Output "Raccourcis Windows crees (Bureau + Menu Demarrer)."
