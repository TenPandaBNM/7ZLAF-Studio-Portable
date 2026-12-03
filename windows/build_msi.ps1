param(
	[string]$OutputPath,
	[Alias('PreviewDir')][string]$AppDir
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$wix = Join-Path $HOME '.dotnet\tools\wix.exe'
if (-not $AppDir) {
	$AppDir = Join-Path $root 'build\qt-preview\dist\7ZLAF Studio'
}
$AppDir = [System.IO.Path]::GetFullPath($AppDir)
$appExeName = '7ZLAF Studio.exe'
$appExe = Join-Path $AppDir $appExeName
$legacyPreviewExe = Join-Path $AppDir '7ZLAF Qt Preview.exe'
if (Test-Path -LiteralPath $legacyPreviewExe -PathType Leaf) {
	throw "Legacy '7ZLAF Qt Preview.exe' found in $AppDir. Clean and rebuild with UI-Overhaul preview\build_qt_preview.ps1 so only '7ZLAF Studio.exe' is packaged."
}
if (-not (Test-Path -LiteralPath $appExe -PathType Leaf)) {
	throw "Qt application build not found: $appExe. Run UI-Overhaul preview\build_qt_preview.ps1 first."
}
if (-not (Test-Path -LiteralPath (Join-Path $AppDir '_internal\PySide6') -PathType Container)) {
	throw "PySide6 runtime missing from $AppDir. Classic Tk builds are no longer packaged; rebuild the Qt application with UI-Overhaul preview\build_qt_preview.ps1."
}
$changelog = Join-Path $AppDir '_internal\full-changelog.html'
if (-not (Test-Path -LiteralPath $changelog -PathType Leaf)) {
	throw "Full master change log not found: $changelog. Rebuild the Qt application before packaging the MSI."
}
foreach ($resource in @('default-album-art.png', 'hardware\zlaf-hwinfo.exe', 'hardware\licenses\lfreist-hwinfo-MIT.txt', 'hardware\licenses\PCI-IDS-LICENSE.txt', 'hardware\licenses\pci.ids-source.txt', 'libs\_7zlaf_fast.dll', 'bin\ffmpeg.exe', 'bin\ffprobe.exe', 'FFmpeg-LICENSE.txt')) {
	if (-not (Test-Path -LiteralPath (Join-Path $AppDir "_internal\$resource") -PathType Leaf)) {
		throw "Required bundled Qt resource missing: $resource. Rebuild with UI-Overhaul preview\build_qt_preview.ps1."
	}
}
$venvPython = Join-Path $root '.windows-build-venv\Scripts\python.exe'
if (-not (Test-Path -LiteralPath $venvPython -PathType Leaf)) {
	throw 'Windows build environment not found. Prepare .windows-build-venv and run UI-Overhaul preview\build_qt_preview.ps1 before packaging the MSI.'
}
& $venvPython -c "import sys; from PyInstaller.archive.readers import CArchiveReader; pkg = CArchiveReader(sys.argv[1]); missing_pkg = [m for m in ('qt_preview', 'pyi_rth_pyside6') if m not in pkg.toc]; pyz = pkg.open_embedded_archive(next(k for k in pkg.toc if k.endswith('.pyz'))); missing_pyz = [m for m in ('7zlaf_player', 'media_services', 'low_end_encoder', 'encoder_benchmark') if m not in pyz.toc]; present_tk = [m for m in ('tkinter', '_tkinter', 'PIL.ImageTk', 'PIL._tkinter_finder') if m in pkg.toc or m in pyz.toc]; errs = (['Missing Qt entrypoint/hooks: ' + ', '.join(missing_pkg)] if missing_pkg else []) + (['Missing bundled Qt/backend modules: ' + ', '.join(missing_pyz)] if missing_pyz else []) + (['Unexpected Tk modules bundled: ' + ', '.join(present_tk)] if present_tk else []); sys.exit('; '.join(errs) if errs else 0)" $appExe
if ($LASTEXITCODE -ne 0) {
	throw "Could not verify the Qt UI, media backend, and V6 encoder modules in $appExeName. Rebuild with UI-Overhaul preview\build_qt_preview.ps1 before packaging the MSI."
}
if (-not (Test-Path -LiteralPath $wix)) {
	throw "WiX CLI not found: $wix. Install it with 'dotnet tool install --global wix --version 5.0.2'."
}
$uiExtension = Join-Path $root '.wix\extensions\WixToolset.UI.wixext\5.0.2\wixext5\WixToolset.UI.wixext.dll'
if (-not (Test-Path -LiteralPath $uiExtension -PathType Leaf)) {
	throw "WiX UI extension 5.0.2 not found. From windows, run: wix extension add WixToolset.UI.wixext/5.0.2"
}

if (-not $OutputPath) {
	$OutputPath = Join-Path $root 'dist\7ZLAF-Studio-0.0.6.0-rc1-x64.msi'
}
$OutputPath = [System.IO.Path]::GetFullPath($OutputPath)
New-Item -ItemType Directory -Path (Split-Path -Parent $OutputPath) -Force | Out-Null
$intermediate = Join-Path $root 'build\msi-intermediate'
New-Item -ItemType Directory -Path $intermediate -Force | Out-Null

Push-Location $root
try {
	& $wix build 'build_msi.wxs' 'installer_ui.wxs' -ext $uiExtension -arch x64 `
		-d "AppDir=$AppDir" -d "AppExeName=$appExeName" -intermediatefolder $intermediate -o $OutputPath
	$buildExitCode = $LASTEXITCODE
}
finally {
	Pop-Location
}
if ($buildExitCode -ne 0) {
	throw 'WiX failed to build the MSI installer. Restore the matching WixToolset.UI.wixext extension if needed.'
}

Write-Output "Built: $OutputPath"
