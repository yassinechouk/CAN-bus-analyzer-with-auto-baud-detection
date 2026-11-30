<#
.SYNOPSIS
  Measure how reliably a serial link carries numbered lines "T <n>" sent by the board.

.DESCRIPTION
  Reads the port for a given time, then reports the lines received, the gaps in the numbering
  (lost lines), the corrupted lines and the useful throughput. Used to pick the host link speed
  of the analyzer (plan Task 7).

.EXAMPLE
  .\tools\serial_rate_check.ps1 -Port COM10 -Baud 2000000 -Seconds 10
#>
param(
  [string]$Port = 'COM10',
  [int]$Baud = 115200,
  [int]$Seconds = 10
)

$p = New-Object System.IO.Ports.SerialPort $Port, $Baud, 'None', 8, 'One'
$p.ReadBufferSize = 16MB
$p.Open()
Start-Sleep -Milliseconds 300
$p.DiscardInBuffer()
$sb = New-Object System.Text.StringBuilder
$t0 = Get-Date
while (((Get-Date) - $t0).TotalSeconds -lt $Seconds) {
  [void]$sb.Append($p.ReadExisting())
  Start-Sleep -Milliseconds 50
}
$elapsed = ((Get-Date) - $t0).TotalSeconds
$p.Close()

$text = $sb.ToString()
$lines = $text -split "`r`n"
# The first and last pieces can be cut by the start and end of the capture.
if ($lines.Count -gt 2) { $lines = $lines[1..($lines.Count - 2)] } else { $lines = @() }

$received = 0; $corrupt = 0; $gaps = 0; $lost = 0; $prev = $null
foreach ($l in $lines) {
  if ($l -match '^T (\d+)$') {
    $n = [uint64]$Matches[1]
    $received++
    if ($null -ne $prev -and $n -ne $prev + 1) { $gaps++; if ($n -gt $prev) { $lost += $n - $prev - 1 } }
    $prev = $n
  } elseif ($l -ne '') {
    $corrupt++
  }
}
[pscustomobject]@{
  Baud          = $Baud
  Seconds       = [math]::Round($elapsed, 1)
  LinesReceived = $received
  LinesPerSec   = [math]::Round($received / $elapsed)
  BytesPerSec   = [math]::Round($text.Length / $elapsed)
  Gaps          = $gaps
  LinesLost     = $lost
  Corrupted     = $corrupt
}
