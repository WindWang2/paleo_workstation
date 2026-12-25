# Launch ui_shell_spike with the same vendored runtime environment that
# scripts/build.ps1::Enter-VendorRuntime wires (DLL search path, GDAL/PROJ
# data, Qt plugin + WebEngine locations). Usage:
#   pwsh -File spikes/ui-shell/run-spike.ps1 --engine ads --shots <dir>
param(
  [Parameter(ValueFromRemainingArguments = $true)]
  [string[]]$SpikeArgs
)
$ErrorActionPreference = 'Stop'
$Prefix = 'C:\Users\wangj.KEVIN\projects\paleo_workstation\vendor\osgeo4w'
$qt = Join-Path $Prefix 'apps\qt6'
$env:QGIS_PREFIX_PATH = Join-Path $Prefix 'apps\qgis'
$env:QT_PLUGIN_PATH = Join-Path $qt 'plugins'
$env:QT_QPA_PLATFORM_PLUGIN_PATH = Join-Path $qt 'plugins\platforms'
$env:QTWEBENGINEPROCESS_PATH = Join-Path $qt 'bin\QtWebEngineProcess.exe'
$env:QTWEBENGINE_RESOURCES_PATH = Join-Path $qt 'resources'
$env:QTWEBENGINE_LOCALES_PATH = Join-Path $qt 'translations\qtwebengine_locales'
$env:GDAL_DATA = Join-Path $Prefix 'apps\gdal\share\gdal'
$env:GDAL_DRIVER_PATH = Join-Path $Prefix 'apps\gdal\lib\gdalplugins'
$env:PDAL_DRIVER_PATH = Join-Path $Prefix 'bin'
$env:PROJ_LIB = Join-Path $Prefix 'share\proj'
$env:PROJ_DATA = Join-Path $Prefix 'share\proj'
$ortLib = Join-Path (Split-Path -Parent $Prefix) 'onnxruntime\lib'
$search = @()
if (Test-Path -LiteralPath $ortLib) { $search += $ortLib }
$search += (Join-Path $Prefix 'bin'), (Join-Path $Prefix 'apps\qgis\bin'), (Join-Path $qt 'bin')
$env:PATH = ($search + @($env:PATH -split ';')) -join ';'

$exe = Join-Path $PSScriptRoot '..\..\.build\win-spike\bin\ui_shell_spike.exe'
& $exe @SpikeArgs
exit $LASTEXITCODE
