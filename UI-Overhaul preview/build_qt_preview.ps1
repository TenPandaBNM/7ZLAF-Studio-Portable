$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$python = Join-Path $root 'windows\.windows-build-venv\Scripts\python.exe'
$icon = Join-Path $root 'dependencies\assets\7zlaf-studio.ico'
$artwork = Join-Path $PSScriptRoot 'default-album-art.png'
$changelog = Join-Path $PSScriptRoot 'full-changelog.html'
$source = Join-Path $PSScriptRoot 'qt_preview.py'
$build = Join-Path $root 'windows\build\qt-preview'
$coreSource = Join-Path $root 'windows\src'
$ffmpeg = Join-Path $root 'windows\build\ffmpeg\ffmpeg.exe'
$ffprobe = Join-Path $root 'windows\build\ffmpeg\ffprobe.exe'
$ffmpegLicense = Join-Path $root 'windows\build\ffmpeg\FFmpeg-LICENSE.txt'

foreach ($path in @($python, $icon, $artwork, $changelog, $source, $ffmpeg, $ffprobe, $ffmpegLicense)) {
	if (-not (Test-Path -LiteralPath $path)) {
		throw "Required file not found: $path"
	}
}

$hardware = Join-Path $build 'hardware'
& $python (Join-Path $root 'dependencies\native\hwinfo\build_hwinfo.py') --build-dir (Join-Path $build 'native-hwinfo') --output-dir $hardware
if ($LASTEXITCODE -ne 0) { throw 'Failed to build required lfreist/hwinfo helper.' }
$helper = Join-Path $hardware 'zlaf-hwinfo.exe'
$licenses = Join-Path $hardware 'licenses'
& (Join-Path $root 'windows\build_native_decoder.ps1')
$decoder = Join-Path $root 'windows\build\native-codec\_7zlaf_fast.dll'

& $python -m PyInstaller --noconfirm --clean --onedir --windowed `
	--name '7ZLAF Qt Preview' --icon $icon --add-data "${icon};." --add-data "${artwork};." --add-data "${changelog};." `
	--add-binary "${helper};hardware" --add-data "${licenses};hardware/licenses" `
	--add-binary "${decoder};libs" --paths $coreSource --hidden-import '7zlaf_player' `
	--collect-all sounddevice --collect-all soundfile --collect-all PIL --collect-all mutagen --collect-all moderngl --collect-all glcontext --collect-all winrt `
	--add-binary "${ffmpeg};bin" --add-binary "${ffprobe};bin" --add-data "${ffmpegLicense};." `
	--distpath (Join-Path $build 'dist') --workpath (Join-Path $build 'work') `
	--specpath $build $source
if ($LASTEXITCODE -ne 0) {
	throw 'Failed to build the Qt preview. Install the Qt preview requirements and PyInstaller in the Windows build environment.'
}
Write-Output "Built preview: $(Join-Path $build 'dist\7ZLAF Qt Preview\7ZLAF Qt Preview.exe')"
