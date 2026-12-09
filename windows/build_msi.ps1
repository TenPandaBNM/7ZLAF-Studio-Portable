param(
	[string]$OutputPath,
	[Alias('PreviewDir')]
	[string]$AppDir
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$repoRoot = Split-Path -Parent $root
$wix = Join-Path $HOME '.dotnet\tools\wix.exe'
if (-not $AppDir) { $AppDir = Join-Path $repoRoot 'native\build' }
$AppDir = [System.IO.Path]::GetFullPath($AppDir)

$exe = Join-Path $AppDir '7ZLAF-Studio.exe'
$coreDll = Join-Path $AppDir '7zlaf_core.dll'
$qtWidgets = Join-Path $AppDir 'Qt6Widgets.dll'
if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) {
	throw "Native C++23 Qt application build not found: $exe. Run 'python native\build_native.py --test' first."
}
if (-not (Test-Path -LiteralPath $coreDll -PathType Leaf)) {
	throw "Native C11/C++23 core DLL missing: $coreDll. Rebuild via 'python native\build_native.py --test'."
}
if (-not (Test-Path -LiteralPath $qtWidgets -PathType Leaf)) {
	throw "Deployed Qt6Widgets.dll missing in $AppDir. Run 'python native\build_native.py' so windeployqt stages Qt 6."
}

$changelogSrc = Join-Path $repoRoot 'UI-Overhaul preview\full-changelog.html'
$defaultArtSrc = Join-Path $repoRoot 'UI-Overhaul preview\default-album-art.png'
$lzmaLicSrc = Join-Path $repoRoot 'native\third_party\liblzma\COPYING.0BSD'
$hwinfoLicDir = Join-Path $repoRoot 'UI-Overhaul preview\hardware\licenses'
foreach ($req in @($changelogSrc, $defaultArtSrc, $lzmaLicSrc,
                   (Join-Path $hwinfoLicDir 'lfreist-hwinfo-MIT.txt'),
                   (Join-Path $hwinfoLicDir 'PCI-IDS-LICENSE.txt'),
                   (Join-Path $hwinfoLicDir 'pci.ids-source.txt'))) {
	if (-not (Test-Path -LiteralPath $req -PathType Leaf)) {
		throw "Required packaging resource or license notice missing: $req"
	}
}

if (-not (Test-Path -LiteralPath $wix)) {
	throw "WiX CLI not found: $wix. Install it with 'dotnet tool install --global wix --version 5.0.2'."
}
$uiExtension = Join-Path $root '.wix\extensions\WixToolset.UI.wixext\5.0.2\wixext5\WixToolset.UI.wixext.dll'
if (-not (Test-Path -LiteralPath $uiExtension -PathType Leaf)) {
	throw "WiX UI extension 5.0.2 not found. From windows, run: wix extension add WixToolset.UI.wixext/5.0.2"
}

$stageDir = Join-Path $root 'build\msi-stage'
if (Test-Path -LiteralPath $stageDir) {
	Remove-Item -LiteralPath $stageDir -Recurse -Force
}
New-Item -ItemType Directory -Path $stageDir -Force | Out-Null

foreach ($binName in @('7ZLAF-Studio.exe', '7zlaf_core.dll', '7zlaf-cli.exe', 'dxcompiler.dll', 'dxil.dll')) {
	$cand = Join-Path $AppDir $binName
	if (Test-Path -LiteralPath $cand -PathType Leaf) {
		Copy-Item -LiteralPath $cand -Destination $stageDir
	}
}
Get-ChildItem -LiteralPath $AppDir -Filter 'Qt6*.dll' -File | Where-Object {
	$_.Name -notmatch 'VirtualKeyboard'
} | ForEach-Object {
	Copy-Item -LiteralPath $_.FullName -Destination $stageDir
}
foreach ($pluginDir in @('generic', 'iconengines', 'imageformats', 'networkinformation', 'platforms', 'styles', 'tls', 'translations')) {
	$srcPlugin = Join-Path $AppDir $pluginDir
	if (Test-Path -LiteralPath $srcPlugin -PathType Container) {
		Copy-Item -LiteralPath $srcPlugin -Destination (Join-Path $stageDir $pluginDir) -Recurse
	}
}
$offscreenCand = Join-Path $stageDir 'platforms\qoffscreen.dll'
if (Test-Path -LiteralPath $offscreenCand -PathType Leaf) {
	Remove-Item -LiteralPath $offscreenCand -Force
}

Copy-Item -LiteralPath $changelogSrc -Destination (Join-Path $stageDir 'full-changelog.html')
Copy-Item -LiteralPath $defaultArtSrc -Destination (Join-Path $stageDir 'default-album-art.png')
$licOut = Join-Path $stageDir 'licenses'
New-Item -ItemType Directory -Path $licOut -Force | Out-Null
Copy-Item -LiteralPath $lzmaLicSrc -Destination (Join-Path $licOut 'liblzma-COPYING.0BSD.txt')
foreach ($licName in @('lfreist-hwinfo-MIT.txt', 'PCI-IDS-LICENSE.txt', 'pci.ids-source.txt')) {
	Copy-Item -LiteralPath (Join-Path $hwinfoLicDir $licName) -Destination (Join-Path $licOut $licName)
}

if (-not $OutputPath) {
	$OutputPath = Join-Path $root 'dist\7ZLAF-Studio-0.0.6.1-beta1-cpp-x64.msi'
}
$OutputPath = [System.IO.Path]::GetFullPath($OutputPath)
New-Item -ItemType Directory -Path (Split-Path -Parent $OutputPath) -Force | Out-Null
$intermediate = Join-Path $root 'build\msi-intermediate'
New-Item -ItemType Directory -Path $intermediate -Force | Out-Null

Push-Location $root
try {
	& $wix build 'build_msi.wxs' 'installer_ui.wxs' -ext $uiExtension -arch x64 `
		-d "AppDir=$stageDir" -intermediatefolder $intermediate -o $OutputPath
	$buildExitCode = $LASTEXITCODE
}
finally {
	Pop-Location
}
if ($buildExitCode -ne 0) {
	throw 'WiX failed to build the MSI installer. Restore the matching WixToolset.UI.wixext extension if needed.'
}

Write-Output "Built: $OutputPath"
