# build_ps1_selftest.ps1 - unit selftest for the -Clean path of scripts/build.ps1.
# Does not run build.ps1 itself (it would enter the VS / vendor flow): the file is
# parsed, the functions under test are extracted from its AST and defined in this
# process, then fed synthetic fixtures. Runs on Windows PowerShell 5.1 and pwsh 7;
# ctest registers build_ps1_selftest when pwsh / powershell is found.
#   pwsh -NoProfile -File tools/build_ps1_selftest.ps1 [-Script <repo>\scripts\build.ps1]
param([string]$Script)
$ErrorActionPreference = 'Stop'
if (-not $Script) { $Script = Join-Path (Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)) 'scripts/build.ps1' }
if ($args.Count -and $args[0] -eq '-Refuse') {
  # Child mode (see case 2): remove a directory that is not a build tree; the
  # function under test must refuse with exit code 1.
  $tokens = $null; $errs = $null
  $ast = [System.Management.Automation.Language.Parser]::ParseFile($Script, [ref]$tokens, [ref]$errs)
  $fns = $ast.FindAll({ $args[0] -is [System.Management.Automation.Language.FunctionDefinitionAst] }, $true)
  foreach ($f in $fns) { if (@('Write-Step', 'Stop-Build', 'Get-ReparsePoints', 'Remove-BuildTree') -contains $f.Name) { Invoke-Expression $f.Extent.Text } }
  Remove-BuildTree $args[1]
  exit 0
}

$tokens = $null; $errs = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($Script, [ref]$tokens, [ref]$errs)
if ($errs.Count) {
  $errs | ForEach-Object { Write-Host ("PARSE ERROR: {0} @ line {1}" -f $_.Message, $_.Extent.StartLineNumber) }
  exit 1
}
$want = 'Write-Step', 'Stop-Build', 'Get-ReparsePoints', 'Remove-BuildTree'
$fns = $ast.FindAll({ $args[0] -is [System.Management.Automation.Language.FunctionDefinitionAst] }, $true)
foreach ($f in $fns) { if ($want -contains $f.Name) { Invoke-Expression $f.Extent.Text } }
foreach ($n in $want) { if (-not (Get-Command $n -CommandType Function -ErrorAction SilentlyContinue)) { throw "function $n not found in $Script" } }

$failures = @()
function Check([bool]$cond, [string]$what) { if ($cond) { Write-Host "  ok    $what" } else { $script:failures += $what; Write-Host "  FAIL  $what" } }

$tmp = Join-Path ([System.IO.Path]::GetTempPath()) ("paleo-build-ps1-selftest-" + [guid]::NewGuid().ToString('N'))
$target = Join-Path $tmp 'target'
$tree = Join-Path $tmp 'tree'
$other = Join-Path $tmp 'not-a-build-tree'
New-Item -ItemType Directory -Force (Join-Path $target 'nested'), (Join-Path $tree 'deep'), $other | Out-Null
Set-Content -LiteralPath (Join-Path $target 'a.txt') -Value 'keep'
Set-Content -LiteralPath (Join-Path (Join-Path $target 'nested') 'inner.txt') -Value 'keep'
Set-Content -LiteralPath (Join-Path $tree 'CMakeCache.txt') -Value '# cache'
Set-Content -LiteralPath (Join-Path (Join-Path $tree 'deep') 'x.obj') -Value 'obj'
Set-Content -LiteralPath (Join-Path $other 'user-file.txt') -Value 'keep'
# Windows junctions need no privilege; non-Windows pwsh uses directory symlinks (no cmd.exe).
if ($env:OS -eq 'Windows_NT') {
  $null = & cmd.exe /d /c mklink /J "$tree\link_top" "$target"
  if ($LASTEXITCODE -ne 0) { throw 'fixture: could not create the top-level junction' }
  $null = & cmd.exe /d /c mklink /J "$tree\deep\link_nested" "$target"
  if ($LASTEXITCODE -ne 0) { throw 'fixture: could not create the nested junction' }
} else {
  $null = New-Item -ItemType SymbolicLink -Path (Join-Path $tree 'link_top') -Target $target
  $null = New-Item -ItemType SymbolicLink -Path (Join-Path (Join-Path $tree 'deep') 'link_nested') -Target $target
}

Write-Host '[1] CMake build tree holding a top-level and a nested junction'
Remove-BuildTree $tree
Check (-not (Test-Path -LiteralPath $tree)) 'build tree removed'
Check (Test-Path -LiteralPath (Join-Path $target 'a.txt')) 'junction target: a.txt kept'
Check (Test-Path -LiteralPath (Join-Path (Join-Path $target 'nested') 'inner.txt')) 'junction target: nested\inner.txt kept'
Check (@(Get-ChildItem -LiteralPath $target -Recurse -Force -File).Count -eq 2) 'junction target still holds exactly its 2 files'

Write-Host '[2] directory that is not a CMake build tree is refused'
$engine = (Get-Process -Id $PID).Path
& $engine -NoProfile -ExecutionPolicy Bypass -File $PSCommandPath -Script $Script -Refuse $other | Out-Null
Check ($LASTEXITCODE -eq 1) 'refused with exit code 1'
Check (Test-Path -LiteralPath (Join-Path $other 'user-file.txt')) 'user file kept'

Write-Host '[3] absent directory is a no-op'
Remove-BuildTree (Join-Path $tmp 'never-existed')
Check (-not (Test-Path -LiteralPath (Join-Path $tmp 'never-existed'))) 'nothing created'

# The tree of case 1 is gone and the remaining fixture holds no link: plain removal.
if (Test-Path -LiteralPath $tree) { throw "fixture tree still present: $tree" }
Remove-Item -LiteralPath $tmp -Recurse -Force
if ($failures.Count) { Write-Host ("FAILED ({0}): {1}" -f $failures.Count, ($failures -join '; ')); exit 1 }
Write-Host ("build_ps1_selftest: PASS on PowerShell {0}" -f $PSVersionTable.PSVersion)
exit 0
