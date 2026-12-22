#requires -Version 5.1
<#
.SYNOPSIS
  Unified Windows build/test entry for the CMake presets.
.DESCRIPTION
  Runs the preset commands against the in-tree build directory .build/<Preset>/
  (CMakePresets.json; see AGENTS.md). Idempotent: configure is a no-op when
  nothing changed and the build is incremental. Nothing outside the repository
  and no machine setting (PATH of the host, registry) is modified; every
  environment change is confined to this process.
    1. When cl.exe is not on PATH, imports the x64 MSVC environment into this
       process (vswhere.exe -> VsDevCmd.bat -arch=amd64 -host_arch=amd64).
    2. Locates cmake and ninja: PATH first, then the CMake shipped with Visual
       Studio when it is at least 3.28, then Qt Tools.
    3. Wires the vendored runtime environment (DLL search path, GDAL/PROJ data,
       Qt plugin paths, host Python) so ctest can run. Same contract as
       Enter-VendorEnvironment in paleo-dev.ps1 - keep the two in sync.
    4. cmake --preset, cmake --build --preset and, with -Test, ctest --preset.
  A failing step ends the script with that step's exit code.
.PARAMETER Preset
  Configure, build and test preset name. Default: win-dev.
.PARAMETER Test
  Run ctest --preset after the build.
.PARAMETER Clean
  Remove .build/<Preset> before configuring. Only a CMake build tree (or an
  empty directory) is removed; junctions and symlinks inside it are unlinked
  first and never followed.
.PARAMETER Targets
  Optional. Build only these targets (comma- or space-separated) instead of the
  whole tree. The compile_commands.json sync target is added automatically.
.PARAMETER CTestArgs
  Optional. Extra whitespace-separated arguments for ctest, e.g. '-R tst_io'
  or '-LE heavy|perf -j1'. A value that starts with '--' has to use the colon
  form, quoted as one token, e.g. -CTestArgs:"--tests-from-file C:\list.txt":
  PowerShell reads a bare '--...' token as the end of the parameter list.
.PARAMETER QgisPrefix
  Optional. Prepared dependency prefix passed as -DQGIS_PREFIX, for a worktree
  that shares the main checkout's vendor\osgeo4w by explicit path instead of a
  junction. Default: this checkout's own vendor\osgeo4w.
.EXAMPLE
  pwsh -File scripts/build.ps1 -Test
.EXAMPLE
  pwsh -File scripts/build.ps1 -Clean
.EXAMPLE
  pwsh -File scripts/build.ps1 -Targets tst_io -Test -CTestArgs '-R tst_io'
#>
[CmdletBinding()]
param(
  [string]$Preset = 'win-dev',
  [switch]$Test,
  [switch]$Clean,
  [string]$Targets = '',
  [string]$CTestArgs = '',
  [string]$QgisPrefix = '',
  [string]$OrtPrefix = ''
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path -Parent $PSScriptRoot
$BuildRoot = Join-Path $RepoRoot '.build'
$BuildDir = Join-Path $BuildRoot $Preset

function Write-Step([string]$Text) { Write-Host "== $Text ==" -ForegroundColor Cyan }

function Stop-Build([string]$Message, [int]$Code = 1) {
  Write-Host "build.ps1: $Message" -ForegroundColor Red
  exit $Code
}

# Visual Studio / Build Tools instance with the MSVC x64 toolset, if vswhere.exe exists.
function Find-VsRoot {
  $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
  if (-not (Test-Path -LiteralPath $vswhere)) { return $null }
  $root = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
  return $root
}

# Reparse points (junctions / symlinks) below $Root. The tree is walked by hand
# and a reparse point is never entered: a recursive Get-ChildItem can descend
# through directory links, which would list (and later unlink) entries of the
# link target, i.e. of vendor/.
function Get-ReparsePoints([string]$Root) {
  $found = New-Object 'System.Collections.Generic.List[string]'
  $pending = New-Object 'System.Collections.Generic.Queue[string]'
  $pending.Enqueue($Root)
  while ($pending.Count -gt 0) {
    foreach ($child in @(Get-ChildItem -LiteralPath $pending.Dequeue() -Force)) {
      if ($child.Attributes -band [IO.FileAttributes]::ReparsePoint) { $found.Add($child.FullName) }
      elseif ($child.PSIsContainer) { $pending.Enqueue($child.FullName) }
    }
  }
  return $found
}

function Remove-BuildTree([string]$Path) {
  if (-not (Test-Path -LiteralPath $Path)) { return }
  $item = Get-Item -LiteralPath $Path -Force
  $isCmakeTree = Test-Path -LiteralPath (Join-Path $Path 'CMakeCache.txt')
  if (($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
      (-not $isCmakeTree -and @(Get-ChildItem -LiteralPath $Path -Force).Count -ne 0)) {
    Stop-Build "refusing to remove '${Path}': not a CMake build tree. Remove it by hand."
  }
  Write-Step "clean: removing $Path"
  foreach ($link in (Get-ReparsePoints $Path)) {
    # rmdir without /s removes the link itself and nothing below its target.
    # Non-Windows pwsh has no cmd.exe; .NET non-recursive Delete unlinks the
    # directory symlink itself and never enters the target (#955).
    if ($env:OS -ne 'Windows_NT') {
      if (Test-Path -LiteralPath $link -PathType Container) {
        [IO.Directory]::Delete($link)
      } else {
        [IO.File]::Delete($link)
      }
    } elseif (Test-Path -LiteralPath $link -PathType Container) {
      & cmd.exe /d /c rmdir /q "$link" | Out-Null
    } else {
      Remove-Item -LiteralPath $link -Force
    }
  }
  Remove-Item -LiteralPath $Path -Recurse -Force
  if (Test-Path -LiteralPath $Path) { Stop-Build "could not remove '${Path}'." }
}

function Enter-MsvcEnvironment {
  $vsRoot = Find-VsRoot
  if (Get-Command cl.exe -CommandType Application -ErrorAction SilentlyContinue) {
    Write-Host 'MSVC environment: cl.exe already on PATH'
    return $vsRoot
  }
  if (-not $vsRoot) {
    Stop-Build 'cl.exe is not on PATH and no Visual Studio / Build Tools instance with the MSVC x64 toolset (Microsoft.VisualStudio.Component.VC.Tools.x86.x64) was found. Install the "Desktop development with C++" workload.'
  }
  $devCmd = Join-Path $vsRoot 'Common7\Tools\VsDevCmd.bat'
  if (-not (Test-Path -LiteralPath $devCmd)) { Stop-Build "VsDevCmd.bat not found under $vsRoot" }
  $env:VSLANG = '1033' # English compiler diagnostics when the English language pack is installed
  $devCommand = '"' + $devCmd + '" -arch=amd64 -host_arch=amd64 >nul && set'
  $lines = & cmd.exe /d /c $devCommand
  if ($LASTEXITCODE -ne 0) { Stop-Build 'VsDevCmd.bat failed to initialize the MSVC environment.' }
  foreach ($line in $lines) {
    if ($line -match '^([^=]+)=(.*)$') {
      [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], 'Process')
    }
  }
  $env:VSLANG = '1033'
  if (-not (Get-Command cl.exe -CommandType Application -ErrorAction SilentlyContinue)) {
    Stop-Build "cl.exe is still not on PATH after importing the environment of $vsRoot"
  }
  Write-Host "MSVC environment: imported from $vsRoot"
  return $vsRoot
}

function Get-CommandVersion([string]$Path) {
  try { $first = & $Path --version | Select-Object -First 1 } catch { return $null }
  if ("$first" -match '(\d+)\.(\d+)\.(\d+)') { return [version]("$($Matches[1]).$($Matches[2]).$($Matches[3])") }
  return $null
}

# First usable cmake.exe among: PATH, the copy shipped with Visual Studio
# (only when new enough for cmake_minimum_required), Qt Tools.
function Resolve-CMake([string]$VsRoot) {
  $candidates = @()
  $onPath = Get-Command cmake.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
  if ($onPath) { $candidates += $onPath.Source }
  if ($VsRoot) { $candidates += (Join-Path $VsRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe') }
  $candidates += (Join-Path $env:SystemDrive 'Qt\Tools\CMake_64\bin\cmake.exe')
  foreach ($candidate in @($candidates | Select-Object -Unique)) {
    if (-not (Test-Path -LiteralPath $candidate -PathType Leaf)) { continue }
    $version = Get-CommandVersion $candidate
    if ($version -and $version -ge [version]'3.28.0') { return $candidate }
    if ($version) { Write-Warning "ignoring $candidate (cmake $version is older than the required 3.28)" }
  }
  return $null
}

function Add-PathFront([string[]]$Directories) {
  $present = @($env:PATH -split ';')
  $added = @($Directories | Where-Object { $_ -and ($present -notcontains $_) })
  if ($added.Count -ne 0) { $env:PATH = ($added + $present) -join ';' }
}

# Runtime environment of the prepared OSGeo4W prefix. Returns $false when the
# directory is not a prepared prefix.
function Enter-VendorRuntime([string]$Prefix) {
  if (-not (Test-Path -LiteralPath (Join-Path $Prefix 'apps\qgis\include\qgsapplication.h'))) { return $false }
  $env:QGIS_PREFIX_PATH = Join-Path $Prefix 'apps\qgis'
  $qt = Join-Path $Prefix 'apps\qt6'
  $env:CMAKE_PREFIX_PATH = $qt
  $env:QT_PLUGIN_PATH = Join-Path $qt 'plugins'
  $env:QT_QPA_PLATFORM_PLUGIN_PATH = Join-Path $qt 'plugins\platforms'
  $env:QTWEBENGINEPROCESS_PATH = Join-Path $qt 'bin\QtWebEngineProcess.exe'
  $env:QTWEBENGINE_RESOURCES_PATH = Join-Path $qt 'resources'
  $env:QTWEBENGINE_LOCALES_PATH = Join-Path $qt 'translations\qtwebengine_locales'
  $gdalData = Join-Path $Prefix 'apps\gdal\share\gdal'
  $env:GDAL_DATA = $gdalData
  $env:GDAL_DRIVER_PATH = Join-Path $Prefix 'apps\gdal\lib\gdalplugins'
  $env:PDAL_DRIVER_PATH = Join-Path $Prefix 'bin'
  $projData = Join-Path $Prefix 'share\proj'
  $env:PROJ_LIB = $projData
  $env:PROJ_DATA = $projData
  # The vendored onnxruntime must precede the OSGeo4W bin directory: OSGeo4W
  # ships onnxruntime 1.17 while the headers in use are 1.30 (ABI 30).
  $ortLib = Join-Path (Split-Path -Parent $Prefix) 'onnxruntime\lib'
  $search = @()
  if (Test-Path -LiteralPath $ortLib) { $search += $ortLib }
  $search += (Join-Path $Prefix 'bin'), (Join-Path $Prefix 'apps\qgis\bin'), (Join-Path $Prefix 'apps\qt6\bin')
  Add-PathFront $search
  return $true
}

if ($Preset -notmatch '^[A-Za-z0-9][A-Za-z0-9._-]*$') {
  Stop-Build "'$Preset' is not a preset name (letters, digits, '.', '_' and '-' only)."
}
Write-Host "repo:   $RepoRoot"
Write-Host "preset: $Preset -> $BuildDir"

if ($Clean) {
  Remove-BuildTree $BuildDir
  if ((Test-Path -LiteralPath $BuildRoot) -and
      -not ((Get-Item -LiteralPath $BuildRoot -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) -and
      @(Get-ChildItem -LiteralPath $BuildRoot -Force).Count -eq 0) {
    Remove-Item -LiteralPath $BuildRoot -Force
  }
}

$vsRoot = Enter-MsvcEnvironment
$cmake = Resolve-CMake $vsRoot
if (-not $cmake) {
  Stop-Build 'cmake >= 3.28 not found. Install CMake (https://cmake.org/download/) or add cmake.exe to PATH.'
}
$cmakeBin = Split-Path -Parent $cmake
$ninjaCandidates = @((Join-Path $cmakeBin 'ninja.exe'))
$ninjaOnPath = Get-Command ninja.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
if ($ninjaOnPath) { $ninjaCandidates += $ninjaOnPath.Source }
if ($vsRoot) { $ninjaCandidates += (Join-Path $vsRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe') }
$ninjaCandidates += (Join-Path $env:SystemDrive 'Qt\Tools\Ninja\ninja.exe')
$ninja = $ninjaCandidates | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
if (-not $ninja) { Stop-Build 'ninja not found. Install Ninja (https://ninja-build.org/) or add ninja.exe to PATH.' }
# cmake, ctest and ninja are then invoked by name, exactly like the documented commands.
Add-PathFront @((Split-Path -Parent $ninja), $cmakeBin)
Write-Host "cmake:  $cmake ($((Get-CommandVersion $cmake)))"
Write-Host "ninja:  $ninja"

# The host interpreter is resolved before the OSGeo4W bin directory goes to the
# front of PATH: its python.exe needs PYTHONHOME and must not shadow the host one.
if (-not $env:PALEO_PYTHON) {
  $hostPython = Get-Command python.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
  if ($hostPython) {
    try {
      & $hostPython.Source -c 'import sys' | Out-Null
      if ($LASTEXITCODE -eq 0) { $env:PALEO_PYTHON = $hostPython.Source }
    } catch { $env:PALEO_PYTHON = $null }
  }
}
if ($env:PALEO_PYTHON) { Write-Host "python: $env:PALEO_PYTHON (set PALEO_PYTHON to override)" }

$configureArgs = @()
$explicitPrefix = -not [string]::IsNullOrEmpty($QgisPrefix)
if (-not $explicitPrefix) { $QgisPrefix = Join-Path $RepoRoot 'vendor\osgeo4w' }
if (Enter-VendorRuntime $QgisPrefix) {
  Write-Host "dependency prefix: $QgisPrefix"
} elseif ($explicitPrefix) {
  Write-Warning "'$QgisPrefix' does not look like a prepared OSGeo4W prefix; leaving the diagnosis to CMake."
} else {
  Write-Host 'dependency prefix: vendor\osgeo4w is not prepared in this checkout; CMake will report how to prepare it.'
}
if ($explicitPrefix) { $configureArgs += "-DQGIS_PREFIX=$QgisPrefix" }
if (-not [string]::IsNullOrEmpty($OrtPrefix)) {
  $configureArgs += "-DPALEO_ORT_PREFIX=$OrtPrefix"
  $configureArgs += "-DPALEO_ONNXRUNTIME=ON"
  $explicitOrtLib = Join-Path $OrtPrefix 'lib'
  if (Test-Path -LiteralPath $explicitOrtLib) { Add-PathFront @($explicitOrtLib) }
}
Add-PathFront @((Join-Path $BuildDir 'bin'))
if ($env:PALEO_PYTHON) {
  $configureArgs += "-DPALEO_TEST_PYTHON=$env:PALEO_PYTHON"
  $configureArgs += "-DPALEO_PYTHON3=$env:PALEO_PYTHON"
  $configureArgs += "-DPython3_EXECUTABLE=$env:PALEO_PYTHON"
}

Write-Step "configure: cmake --preset $Preset"
& cmake --preset $Preset @configureArgs
if ($LASTEXITCODE -ne 0) { Stop-Build "configure failed (exit $LASTEXITCODE)" $LASTEXITCODE }

$targetList = @($Targets -split '[,\s]+' | Where-Object { $_ })
if ($targetList.Count -ne 0) {
  # A targeted build leaves out the ALL target that keeps <repo>\compile_commands.json
  # in step with the build tree, so the sync target joins the requested ones.
  if (($targetList -notcontains 'sync_compile_commands') -and
      (Select-String -LiteralPath (Join-Path $BuildDir 'build.ninja') -Pattern '^build sync_compile_commands:' -Quiet)) {
    $targetList += 'sync_compile_commands'
  }
  Write-Step "build: cmake --build --preset $Preset --target $($targetList -join ' ')"
  & cmake --build --preset $Preset --target @targetList
} else {
  Write-Step "build: cmake --build --preset $Preset"
  & cmake --build --preset $Preset
}
if ($LASTEXITCODE -ne 0) { Stop-Build "build failed (exit $LASTEXITCODE)" $LASTEXITCODE }

if ($Test) {
  $ctestArguments = @($CTestArgs -split '\s+' | Where-Object { $_ })
  Write-Step "test: ctest --preset $Preset $($ctestArguments -join ' ')"
  & ctest --preset $Preset @ctestArguments
  if ($LASTEXITCODE -ne 0) { Stop-Build "tests failed (exit $LASTEXITCODE)" $LASTEXITCODE }
}
Write-Host "done: $BuildDir"
exit 0
