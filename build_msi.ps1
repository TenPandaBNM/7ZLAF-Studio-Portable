param(
	[string]$OutputPath
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$wix = Join-Path $HOME '.dotnet\tools\wix.exe'
$exe = Join-Path $root 'dist\7ZLAF Studio\7ZLAF Studio.exe'
$wxs = Join-Path $root 'build_msi.wxs'

if (-not (Test-Path -LiteralPath $exe)) {
	throw "Windows application build not found: $exe. Run build_windows.ps1 first."
}
if (-not (Test-Path -LiteralPath $wix)) {
	throw "WiX CLI not found: $wix. Install it with 'dotnet tool install --global wix'."
}

if (-not $OutputPath) {
	$OutputPath = Join-Path $root 'dist\7ZLAF-Studio-v0.0.5.31b-x64.msi'
}
$OutputPath = [System.IO.Path]::GetFullPath($OutputPath)
New-Item -ItemType Directory -Path (Split-Path -Parent $OutputPath) -Force | Out-Null

Push-Location $root
try {
	& $wix build $wxs -arch x64 -o $OutputPath
	$buildExitCode = $LASTEXITCODE
}
finally {
	Pop-Location
}
if ($buildExitCode -ne 0) {
	throw 'WiX failed to build the MSI installer.'
}

Write-Output "Built: $OutputPath"
