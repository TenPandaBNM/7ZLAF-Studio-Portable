param(
	[string]$FfmpegPath,
	[switch]$SkipDependencyInstall
)

$ErrorActionPreference = 'Stop'

$root = $PSScriptRoot
$repoRoot = Split-Path -Parent $root
$source = Join-Path $root 'src\7zlaf_player.py'
$iconPng = Join-Path $repoRoot 'dependencies\assets\7zlaf-studio-icon.png'
$iconIco = Join-Path $repoRoot 'dependencies\assets\7zlaf-studio.ico'
$venv = Join-Path $root '.windows-build-venv'
$python = Join-Path $venv 'Scripts\python.exe'
$buildDir = Join-Path $root 'build'
$distDir = Join-Path $root 'dist'
$specDir = Join-Path $buildDir 'pyinstaller'
$ffmpegDir = Join-Path $buildDir 'ffmpeg'

if (-not (Test-Path -LiteralPath $source)) {
	throw "Application source not found: $source"
}
if (-not (Test-Path -LiteralPath $iconPng) -or -not (Test-Path -LiteralPath $iconIco)) {
	throw 'Application icon files are missing. Add the PNG artwork and generated ICO before building.'
}

if (-not (Test-Path -LiteralPath $python)) {
	& python -m venv $venv
	if ($LASTEXITCODE -ne 0) {
		throw 'Failed to create the Windows build environment.'
	}
}

$vsWhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (Test-Path -LiteralPath $vsWhere) {
	$vsInstall = & $vsWhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
	if ($vsInstall) {
		$vcRoot = Join-Path $vsInstall 'VC'
		$versionFile = Join-Path $vcRoot 'Auxiliary\Build\Microsoft.VCToolsVersion.default.txt'
		if (Test-Path -LiteralPath $versionFile) {
			$vcVersion = (Get-Content -LiteralPath $versionFile -Raw).Trim()
			$vcTools = Join-Path $vcRoot "Tools\MSVC\$vcVersion"
			$sdkRoot = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10'
			$sdkVersion = Get-ChildItem -LiteralPath (Join-Path $sdkRoot 'Include') -Directory -ErrorAction SilentlyContinue |
				Where-Object { Test-Path (Join-Path $_.FullName 'ucrt') } |
				Sort-Object { [version]$_.Name } -Descending |
				Select-Object -First 1
			$compiler = Join-Path $vcTools 'bin\Hostx64\x64\cl.exe'
			if ($sdkVersion -and (Test-Path -LiteralPath $compiler)) {
				$sdk = $sdkVersion.Name
				$vcIncludes = @(
					(Join-Path $vcTools 'include'), (Join-Path $vcTools 'ATLMFC\include'),
					(Join-Path $sdkRoot "Include\$sdk\ucrt"), (Join-Path $sdkRoot "Include\$sdk\shared"),
					(Join-Path $sdkRoot "Include\$sdk\um"), (Join-Path $sdkRoot "Include\$sdk\winrt"),
					(Join-Path $sdkRoot "Include\$sdk\cppwinrt")
			)
				$vcLibraries = @(
					(Join-Path $vcTools 'lib\x64'), (Join-Path $vcTools 'ATLMFC\lib\x64'),
					(Join-Path $sdkRoot "Lib\$sdk\ucrt\x64"), (Join-Path $sdkRoot "Lib\$sdk\um\x64")
				)
				$env:PATH = "$(Split-Path -Parent $compiler);$env:PATH"
				$env:INCLUDE = (($vcIncludes + @($env:INCLUDE)) -join ';')
				$env:LIB = (($vcLibraries + @($env:LIB)) -join ';')
				$env:DISTUTILS_USE_SDK = '1'
				$env:VCToolsInstallDir = "$vcTools\"
				$env:WindowsSdkDir = "$sdkRoot\"
				$env:WindowsSDKVersion = "$sdk\"
				$env:Platform = 'x64'
			}
		}
	}
}

if (-not $SkipDependencyInstall) {
	& $python -m pip install -r (Join-Path $repoRoot 'dependencies\python\requirements-windows.txt')
	if ($LASTEXITCODE -ne 0) {
		throw 'Failed to install Windows build requirements.'
	}
}

if (-not $FfmpegPath) {
	$packageRoot = Join-Path $env:LOCALAPPDATA 'Microsoft\WinGet\Packages'
	$ffmpegPackages = Get-ChildItem -LiteralPath $packageRoot -Directory -Filter 'BtbN.FFmpeg.LGPL.*' -ErrorAction SilentlyContinue
	$FfmpegPath = ($ffmpegPackages | ForEach-Object {
		Get-ChildItem -LiteralPath $_.FullName -Filter 'ffmpeg.exe' -Recurse -ErrorAction SilentlyContinue
	} | Select-Object -First 1).FullName
}

if (-not $FfmpegPath -or -not (Test-Path -LiteralPath $FfmpegPath)) {
	throw 'Install the BtbN static LGPL FFmpeg package or pass its ffmpeg.exe path with -FfmpegPath.'
}

$ffmpegBinDir = Split-Path -Parent $FfmpegPath
$ffprobePath = Join-Path $ffmpegBinDir 'ffprobe.exe'
if (-not (Test-Path -LiteralPath $ffprobePath)) {
	throw "FFprobe is required alongside FFmpeg to preserve source sample rate and channel count: $ffprobePath"
}
$ffmpegLicense = Join-Path (Split-Path -Parent $ffmpegBinDir) 'LICENSE.txt'
if (-not (Test-Path -LiteralPath $ffmpegLicense)) {
	throw "FFmpeg license file not found: $ffmpegLicense"
}

New-Item -ItemType Directory -Path $ffmpegDir -Force | Out-Null
Copy-Item -LiteralPath $FfmpegPath -Destination (Join-Path $ffmpegDir 'ffmpeg.exe') -Force
Copy-Item -LiteralPath $ffprobePath -Destination (Join-Path $ffmpegDir 'ffprobe.exe') -Force
Copy-Item -LiteralPath $ffmpegLicense -Destination (Join-Path $ffmpegDir 'FFmpeg-LICENSE.txt') -Force

& (Join-Path $root 'build_native_decoder.ps1')
$decoder = Join-Path $buildDir 'native-codec\_7zlaf_fast.dll'

& $python -m PyInstaller `
	--noconfirm `
	--clean `
	--onedir `
	--windowed `
	--name '7ZLAF Studio' `
	--icon $iconIco `
	--add-data "$iconPng;." `
	--collect-all numpy `
	--collect-all sounddevice `
	--collect-all PIL `
	--collect-all soundfile `
	--collect-all mutagen `
	--collect-all moderngl `
	--collect-all glcontext `
	--add-binary "${decoder};libs" `
	--add-binary "$(Join-Path $ffmpegDir 'ffmpeg.exe');bin" `
	--add-binary "$(Join-Path $ffmpegDir 'ffprobe.exe');bin" `
	--add-data "$(Join-Path $ffmpegDir 'FFmpeg-LICENSE.txt');." `
	--distpath $distDir `
	--workpath $specDir `
	--specpath $specDir `
	$source

if ($LASTEXITCODE -ne 0) {
	throw 'PyInstaller failed to build 7ZLAF Studio.'
}

Write-Output "Built: $(Join-Path $distDir '7ZLAF Studio\7ZLAF Studio.exe')"
