param(
	[string]$OutputPath,
	[string]$PublishDir,
	[string]$PreviewDir
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$wix = Join-Path $HOME '.dotnet\tools\wix.exe'
if (-not $PublishDir) { $PublishDir = Join-Path $root 'dist\7ZLAF Studio' }
if (-not $PreviewDir) { $PreviewDir = Join-Path $root 'build\qt-preview\dist\7ZLAF Qt Preview' }
$PublishDir = [System.IO.Path]::GetFullPath($PublishDir)
$PreviewDir = [System.IO.Path]::GetFullPath($PreviewDir)
$exe = Join-Path $PublishDir '7ZLAF Studio.exe'
$previewExe = Join-Path $PreviewDir '7ZLAF Qt Preview.exe'
if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) {
	throw "Windows application build not found: $exe. Run build_windows.ps1 first."
}
if (-not (Test-Path -LiteralPath $previewExe -PathType Leaf)) {
	throw "Qt preview build not found: $previewExe. Run UI-Overhaul preview\build_qt_preview.ps1 first."
}
if (-not (Test-Path -LiteralPath (Join-Path $PublishDir '_internal\libs\_7zlaf_fast.dll') -PathType Leaf)) {
	throw 'Native decoder missing from the classic app. Rebuild the Windows application.'
}
foreach ($classicResource in @('bin\ffmpeg.exe', 'bin\ffprobe.exe', 'FFmpeg-LICENSE.txt')) {
	if (-not (Test-Path -LiteralPath (Join-Path $PublishDir "_internal\$classicResource") -PathType Leaf)) {
		throw "Required bundled classic resource missing: $classicResource. Rebuild the Windows application."
	}
}
$venvPython = Join-Path $root '.windows-build-venv\Scripts\python.exe'
if (-not (Test-Path -LiteralPath $venvPython -PathType Leaf)) {
	throw 'Windows build environment not found. Run build_windows.ps1 before packaging the MSI.'
}
& $venvPython -c "import sys; from PyInstaller.archive.readers import CArchiveReader; pkg = CArchiveReader(sys.argv[1]); pyz = pkg.open_embedded_archive(next(k for k in pkg.toc if k.endswith('.pyz'))); missing = [m for m in ('low_end_encoder', 'encoder_benchmark') if m not in pyz.toc]; sys.exit('Missing bundled classic modules: ' + ', '.join(missing) if missing else 0)" $exe
if ($LASTEXITCODE -ne 0) {
	throw 'Could not verify the shared V6 encoder modules in 7ZLAF Studio.exe. Rebuild with build_windows.ps1 before packaging the MSI.'
}
$previewChangelog = Join-Path $PreviewDir '_internal\full-changelog.html'
if (-not (Test-Path -LiteralPath $previewChangelog -PathType Leaf)) {
	throw "Full master change log not found: $previewChangelog. Rebuild the Qt preview before packaging the MSI."
}
foreach ($resource in @('hardware\zlaf-hwinfo.exe', 'hardware\licenses\lfreist-hwinfo-MIT.txt', 'hardware\licenses\PCI-IDS-LICENSE.txt', 'hardware\licenses\pci.ids-source.txt', 'libs\_7zlaf_fast.dll', 'bin\ffmpeg.exe', 'bin\ffprobe.exe', 'FFmpeg-LICENSE.txt')) {
	if (-not (Test-Path -LiteralPath (Join-Path $PreviewDir "_internal\$resource") -PathType Leaf)) {
		throw "Required bundled preview resource missing: $resource. Rebuild the Qt preview."
	}
}
if (-not (Test-Path -LiteralPath $wix)) {
	throw "WiX CLI not found: $wix. Install it with 'dotnet tool install --global wix'."
}
$uiExtension = Join-Path $root '.wix\extensions\WixToolset.UI.wixext\5.0.2\wixext5\WixToolset.UI.wixext.dll'
if (-not (Test-Path -LiteralPath $uiExtension -PathType Leaf)) {
	throw "WiX UI extension 5.0.2 not found. From windows, run: wix extension add WixToolset.UI.wixext/5.0.2"
}

if (-not $OutputPath) {
	$OutputPath = Join-Path $root 'dist\7ZLAF-Studio-0.0.6.0-rc1-preview-x64.msi'
}
$OutputPath = [System.IO.Path]::GetFullPath($OutputPath)
New-Item -ItemType Directory -Path (Split-Path -Parent $OutputPath) -Force | Out-Null
$intermediate = Join-Path $root 'build\msi-intermediate'
New-Item -ItemType Directory -Path $intermediate -Force | Out-Null

Push-Location $root
try {
	& $wix build 'build_msi.wxs' 'installer_ui.wxs' -ext $uiExtension -arch x64 `
		-d "PublishDir=$PublishDir" -d "PreviewDir=$PreviewDir" -intermediatefolder $intermediate -o $OutputPath
	$buildExitCode = $LASTEXITCODE
}
finally {
	Pop-Location
}
if ($buildExitCode -ne 0) {
	throw 'WiX failed to build the MSI installer. Restore the matching WixToolset.UI.wixext extension if needed.'
}

Write-Output "Built: $OutputPath"
