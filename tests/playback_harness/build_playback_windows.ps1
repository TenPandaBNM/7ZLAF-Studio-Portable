param(
	[string]$Python = 'python',
	[string]$CMake = 'cmake',
	[string]$DistPath = ''
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$build = Join-Path $root 'build\playback-harness'
$hwbuild = Join-Path $build 'hwinfo'
$dist = if ($DistPath) { $DistPath } else { Join-Path $build 'dist' }
$source = Join-Path $root 'legacy\python_classic\windows\src\7zlaf_player.py'
$fastSrc = Join-Path $root 'legacy\python_classic\codec\_7zlaf_fast.c'
$iconPath = Join-Path $root 'assets\7zlaf-studio.ico'
if (-not (Test-Path -LiteralPath $source -PathType Leaf)) {
	throw "Classic Windows player source not found: $source"
}
if (-not (Test-Path -LiteralPath $fastSrc -PathType Leaf)) {
	throw "Native C11 decoder source not found: $fastSrc"
}

$codecDir = Join-Path $build 'native-codec'
New-Item -ItemType Directory -Path $codecDir -Force | Out-Null
$codec = Join-Path $codecDir '_7zlaf_fast.dll'
$codecObj = Join-Path $codecDir '_7zlaf_fast.obj'
$codecLib = Join-Path $codecDir '_7zlaf_fast.lib'

$vcvars = $null
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (Test-Path -LiteralPath $vswhere -PathType Leaf) {
	$vsInstall = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
	if ($LASTEXITCODE -eq 0 -and $vsInstall) {
		$candVcvars = Join-Path $vsInstall 'VC\Auxiliary\Build\vcvars64.bat'
		if (Test-Path -LiteralPath $candVcvars -PathType Leaf) { $vcvars = $candVcvars }
	}
}
if (-not $vcvars) {
	$repoDrive = Split-Path -Qualifier $root
	foreach ($btCand in @(
		$(if ($repoDrive) { Join-Path "$repoDrive\" 'BuildTools\VC\Auxiliary\Build\vcvars64.bat' }),
		'F:\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
	)) {
		if ($btCand -and (Test-Path -LiteralPath $btCand -PathType Leaf)) {
			$vcvars = $btCand
			break
		}
	}
}
if ($vcvars) {
	$clCmd = 'call "{0}" >nul && cl /nologo /std:c11 /O2 /MT /LD "{1}" /Fo"{2}" /Fe"{3}" /link /IMPLIB:"{4}"' -f $vcvars, $fastSrc, $codecObj, $codec, $codecLib
	& $env:ComSpec /d /c $clCmd
} elseif (Get-Command cl.exe -ErrorAction SilentlyContinue) {
	& cl.exe /nologo /std:c11 /O2 /MT /LD $fastSrc "/Fo$codecObj" "/Fe$codec" /link "/IMPLIB:$codecLib"
} else {
	throw 'Visual C++ x64 build tools (vcvars64.bat or cl.exe) are required to build _7zlaf_fast.dll.'
}
if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $codec -PathType Leaf)) {
	throw 'Native decoder build did not produce _7zlaf_fast.dll.'
}

$hwSource = Join-Path $root 'third_party\hwinfo'
$hwCache = Join-Path $hwbuild 'CMakeCache.txt'
if ((Test-Path -LiteralPath $hwCache) -and -not (Select-String -LiteralPath $hwCache -SimpleMatch -Quiet "third_party/hwinfo") -and -not (Select-String -LiteralPath $hwCache -SimpleMatch -Quiet "third_party\hwinfo")) {
	Remove-Item -LiteralPath $hwbuild -Recurse -Force
}
& $CMake -S $hwSource -B $hwbuild -A x64 -DZLAF_HWINFO_BUILD_EXAMPLES=ON
if ($LASTEXITCODE -ne 0) { throw 'hwinfo configuration failed; install CMake, Git and a C++23 MSVC toolchain.' }
& $CMake --build $hwbuild --config Release --target system_info
if ($LASTEXITCODE -ne 0) { throw 'hwinfo build failed.' }
$helper = Join-Path $hwbuild 'Release\system_info.exe'
if (-not (Test-Path -LiteralPath $helper -PathType Leaf)) {
	$altHelper = Join-Path $hwbuild 'system_info.exe'
	if (Test-Path -LiteralPath $altHelper -PathType Leaf) { $helper = $altHelper }
}
$license = Join-Path $root 'third_party\licenses\lfreist-hwinfo-MIT.txt'
if (-not (Test-Path -LiteralPath $license -PathType Leaf)) {
	$license = Join-Path $hwbuild '_deps\hwinfo-src\LICENSE'
}
if (-not (Test-Path -LiteralPath $helper -PathType Leaf) -or -not (Test-Path -LiteralPath $license -PathType Leaf)) {
	throw 'hwinfo helper or MIT license missing.'
}

$pyiArgs = @(
	'-m', 'PyInstaller', '--noconfirm', '--clean', '--onefile', '--console',
	'--name', '7ZLAF Playback Harness',
	'--paths', (Split-Path -Parent $source), '--paths', $PSScriptRoot,
	'--hidden-import', '7zlaf_player', '--hidden-import', 'PySide6.QtWidgets',
	'--add-data', "$source;legacy\python_classic\windows\src",
	'--add-data', "$license;hwinfo",
	'--add-binary', "$helper;hwinfo",
	'--add-binary', "$codec;.",
	'--distpath', $dist, '--workpath', (Join-Path $build 'work'), '--specpath', $build
)
if (Test-Path -LiteralPath $iconPath -PathType Leaf) {
	$pyiArgs += @('--icon', $iconPath)
}
$pyiArgs += (Join-Path $PSScriptRoot 'playback_app.py')
& $Python @pyiArgs
if ($LASTEXITCODE -ne 0) { throw 'PyInstaller failed; install PySide6, NumPy, sounddevice and PyInstaller in the selected Python environment.' }
Write-Output "Built $(Join-Path $dist '7ZLAF Playback Harness.exe')"
