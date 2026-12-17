param(
	[string]$Python = 'python',
	[string]$BuildDir = ''
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$build = if ($BuildDir) { $BuildDir } elseif ($env:ZLAF_BUILD_DIR) { $env:ZLAF_BUILD_DIR } else { Join-Path $root 'build' }

Push-Location $root
try {
	& $Python (Join-Path $root 'scripts\build.py') --build-dir $build --ui slint
	if ($LASTEXITCODE -ne 0) { throw 'scripts/build.py failed while building native 7zlaf-cli / Studio.' }
} finally {
	Pop-Location
}

$cli = Join-Path $build '7zlaf-cli.exe'
if (-not (Test-Path -LiteralPath $cli -PathType Leaf)) {
	$alt = Join-Path $build 'Release\7zlaf-cli.exe'
	if (Test-Path -LiteralPath $alt -PathType Leaf) { $cli = $alt }
}
if (-not (Test-Path -LiteralPath $cli -PathType Leaf)) {
	throw "Native 7zlaf-cli.exe was not produced under $build"
}
Write-Output "Native playback harness ready: $cli"
Write-Output "Run: python -m unittest discover -s tests/playback_harness -p test_playback.py -v"
