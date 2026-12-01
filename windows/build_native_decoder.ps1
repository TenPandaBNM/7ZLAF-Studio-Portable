param(
	[string]$OutputDir = (Join-Path $PSScriptRoot 'build\native-codec')
)

$ErrorActionPreference = 'Stop'
$source = Join-Path (Split-Path -Parent $PSScriptRoot) 'linux\7ZLAF_Studio_Portable\_7zlaf_fast.c'
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $source) -or -not (Test-Path -LiteralPath $vswhere)) {
	throw 'Native decoder source or Visual Studio Installer locator is missing.'
}
$install = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if ($LASTEXITCODE -ne 0 -or -not $install) {
	throw 'Visual C++ x64 build tools are required for the native decoder.'
}
$vcvars = Join-Path $install 'VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path -LiteralPath $vcvars)) { throw "Visual C++ environment not found: $vcvars" }
New-Item -ItemType Directory -Path $OutputDir -Force | Out-Null
$output = Join-Path (Resolve-Path -LiteralPath $OutputDir).Path '_7zlaf_fast.dll'
$object = Join-Path (Resolve-Path -LiteralPath $OutputDir).Path '_7zlaf_fast.obj'
$importLib = Join-Path (Resolve-Path -LiteralPath $OutputDir).Path '_7zlaf_fast.lib'
$basePath = "$env:SystemRoot\System32;$env:SystemRoot;$env:SystemRoot\System32\Wbem;$(Split-Path -Parent $vswhere)"
$command = 'set "PATH={0}" && call "{1}" >nul && cl /nologo /std:c11 /O2 /MT /LD "{2}" /Fo"{3}" /Fe"{4}" /link /IMPLIB:"{5}"' -f $basePath, $vcvars, $source, $object, $output, $importLib
& $env:ComSpec /d /c $command
if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $output)) {
	throw 'Failed to build the baseline x64 native decoder.'
}
Write-Output "Built baseline x64 decoder: $output"
