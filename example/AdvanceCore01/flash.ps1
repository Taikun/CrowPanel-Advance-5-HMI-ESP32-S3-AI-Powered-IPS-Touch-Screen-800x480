param(
  [Parameter(Mandatory)][string]$Port,
  [Parameter(Mandatory)][ValidatePattern('^0x[0-9A-Fa-f]+$')][string]$AppOffset,
  [Parameter(Mandatory)][string]$BackupPath,
  [string]$FirmwarePath = (Join-Path $PSScriptRoot 'build/AdvanceCore01.ino.bin')
)
$ErrorActionPreference = 'Stop'
$backup = [System.IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $BackupPath).Path)
if ($backup.Length -ne 16777216) { throw 'A complete 16 MB flash backup is required.' }
$applicationOffset = [Convert]::ToUInt32($AppOffset.Substring(2), 16)
$partitionSize = 0
for ($partOffset = 0x8000; $partOffset -lt 0x9000; $partOffset += 32) {
  if ($backup[$partOffset] -ne 0xAA -or $backup[$partOffset + 1] -ne 0x50) { break }
  if ($backup[$partOffset + 2] -eq 0 -and [BitConverter]::ToUInt32($backup, $partOffset + 4) -eq $applicationOffset) {
    $partitionSize = [BitConverter]::ToUInt32($backup, $partOffset + 8)
    break
  }
}
if ($partitionSize -eq 0) { throw 'The supplied offset is not an application partition in the backup.' }
$firmware = Get-Item -LiteralPath $FirmwarePath
if ($firmware.Length -gt $partitionSize) { throw 'Firmware exceeds the original application partition.' }
# The caller must identify the active application; preserve bootloader, partition table and NVS.
& python -m esptool --chip esp32s3 --port $Port --baud 460800 write-flash $AppOffset $firmware.FullName
if ($LASTEXITCODE -ne 0) { throw 'Advance firmware upload failed.' }
