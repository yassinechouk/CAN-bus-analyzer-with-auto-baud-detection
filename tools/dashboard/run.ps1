<#
.SYNOPSIS
  Start the whole bench: ECU simulator on the Pi, dashboard server on the PC, browser.

.DESCRIPTION
  Copies tools/pi to the Pi, (re)starts the simulator there as root (asks for the Pi sudo
  password, never stored), then runs server.py and opens http://127.0.0.1:8080.
  The analyzer must run the bench ACK build (APP_BENCH_ACK 1): the Pi is otherwise alone on the
  bus and nothing would acknowledge its frames.

.EXAMPLE
  .\tools\dashboard\run.ps1
  .\tools\dashboard\run.ps1 -Pi 'fe80::2ecf:67ff:fed2:98b4%12' -Com COM10
  .\tools\dashboard\run.ps1 -Demo      # no hardware: the whole bench simulated on this PC
#>
param(
  [string]$Pi = 'fe80::2ecf:67ff:fed2:98b4%12',
  [string]$User = 'rpi5',
  [string]$Com = 'COM10',
  [int]$Http = 8080,
  [switch]$NoPi,
  [switch]$Demo
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$py = Join-Path $here '.venv\Scripts\python.exe'
if (-not (Test-Path $py)) { throw "Python environment missing: see docs/DASHBOARD.md (setup)" }

if ($Demo) {
  Start-Process "http://127.0.0.1:$Http"
  & $py (Join-Path $here 'server.py') --demo --http $Http
  return
}

if (-not $NoPi) {
  $src = Join-Path $here '..\pi'
  ssh -o BatchMode=yes "$User@$Pi" 'mkdir -p ~/ecusim-app'
  scp -6 -q -o BatchMode=yes -r "$src\ecusim" "$src\start.sh" "$User@[$Pi]:ecusim-app/"
  $secure = Read-Host "Pi sudo password for $User" -AsSecureString
  $plain = [Runtime.InteropServices.Marshal]::PtrToStringAuto([Runtime.InteropServices.Marshal]::SecureStringToBSTR($secure))
  $plain | ssh -o BatchMode=yes "$User@$Pi" 'sudo -S -p "" sh ~/ecusim-app/start.sh'
  $plain = $null
}

Start-Process "http://127.0.0.1:$Http"
& $py (Join-Path $here 'server.py') --com $Com --pi $Pi --http $Http
