param(
	[string]$Python = 'python',
	[string]$CMake = 'cmake',
	[string]$DistPath = ''
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root 'windows\build\playback-harness'
$hwbuild = Join-Path $build 'hwinfo'
$dist = if ($DistPath) { $DistPath } else { Join-Path $build 'dist' }
$source = Join-Path $root 'windows\src\7zlaf_player.py'
$codecDir = Join-Path $root 'windows\build\native-codec'
& (Join-Path $root 'windows\build_native_decoder.ps1') -OutputDir $codecDir
$codec = Join-Path $codecDir '_7zlaf_fast.dll'
if (-not (Test-Path -LiteralPath $codec)) { throw 'Native decoder build did not produce _7zlaf_fast.dll.' }

$hwSource = Join-Path $root 'dependencies\native\hwinfo'
$hwCache = Join-Path $hwbuild 'CMakeCache.txt'
if ((Test-Path -LiteralPath $hwCache) -and -not (Select-String -LiteralPath $hwCache -SimpleMatch -Quiet "dependencies/native/hwinfo") -and -not (Select-String -LiteralPath $hwCache -SimpleMatch -Quiet "dependencies\native\hwinfo")) {
	Remove-Item -LiteralPath $hwbuild -Recurse -Force
}
& $CMake -S $hwSource -B $hwbuild -A x64 -DZLAF_HWINFO_BUILD_EXAMPLES=ON
if ($LASTEXITCODE -ne 0) { throw 'hwinfo configuration failed; install CMake, Git and a C++23 MSVC toolchain.' }
& $CMake --build $hwbuild --config Release --target system_info
if ($LASTEXITCODE -ne 0) { throw 'hwinfo build failed.' }
$helper = Join-Path $hwbuild 'Release\system_info.exe'
$license = Join-Path $hwbuild '_deps\hwinfo-src\LICENSE'
if (-not (Test-Path -LiteralPath $helper) -or -not (Test-Path -LiteralPath $license)) { throw 'hwinfo helper or MIT license missing.' }
& $Python -m PyInstaller --noconfirm --clean --onefile --console `
	--name '7ZLAF Playback Harness' `
	--paths (Split-Path -Parent $source) --hidden-import 7zlaf_player --hidden-import PySide6.QtWidgets `
	--add-data "$source;windows\src" `
	--add-data "$license;hwinfo" `
	--add-binary "$helper;hwinfo" `
	--add-binary "$codec;." `
	--distpath $dist --workpath (Join-Path $build 'work') --specpath $build `
	(Join-Path $PSScriptRoot 'playback_app.py')
if ($LASTEXITCODE -ne 0) { throw 'PyInstaller failed; install PySide6, NumPy, sounddevice and PyInstaller in the selected Python environment.' }
Write-Output "Built $(Join-Path $dist '7ZLAF Playback Harness.exe')"
