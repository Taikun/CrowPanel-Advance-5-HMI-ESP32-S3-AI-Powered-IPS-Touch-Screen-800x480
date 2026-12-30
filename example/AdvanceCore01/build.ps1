param([string]$ArduinoCli = 'arduino-cli', [string]$ConfigFile = '', [string]$ArduinoJsonLibrary = '')
$ErrorActionPreference = 'Stop'
if (-not (Test-Path -LiteralPath (Join-Path $PSScriptRoot 'panel_config.h'))) {
  throw 'Copy panel_config.example.h to panel_config.h and supply your private endpoint configuration.'
}
$buildArgs = @(
  'compile', '-b', 'esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,CDCOnBoot=default,PartitionScheme=huge_app',
  '--build-property', 'upload.maximum_size=3145728',
  '--library', (Join-Path $PSScriptRoot '../../libraries/Adafruit_GFX_Library'),
  '--library', (Join-Path $PSScriptRoot '../../libraries/Adafruit_BusIO'),
  '--build-path', (Join-Path $PSScriptRoot 'build')
)
if ($ConfigFile) { $buildArgs += @('--config-file', $ConfigFile) }
if ($ArduinoJsonLibrary) { $buildArgs += @('--library', $ArduinoJsonLibrary) }
$buildArgs += $PSScriptRoot
& $ArduinoCli @buildArgs
if ($LASTEXITCODE -ne 0) { throw 'Advance firmware compilation failed.' }
