param(
	[string]$OutputPath,
	[Alias('PreviewDir')]
	[string]$AppDir
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$repoRoot = Split-Path -Parent (Split-Path -Parent $root)
$wix = Join-Path $HOME '.dotnet\tools\wix.exe'
if (-not $AppDir) { $AppDir = Join-Path $repoRoot 'build' }
$AppDir = [System.IO.Path]::GetFullPath($AppDir)

$exe = Join-Path $AppDir '7ZLAF-Studio.exe'
$coreDll = Join-Path $AppDir '7zlaf_core.dll'
$qtWidgets = Join-Path $AppDir 'Qt6Widgets.dll'
if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) {
	throw "Native C++23 Qt application build not found: $exe. Run 'python scripts\build.py --test' first."
}
if (-not (Test-Path -LiteralPath $coreDll -PathType Leaf)) {
	throw "Native C11/C++23 core DLL missing: $coreDll. Rebuild via 'python scripts\build.py --test'."
}
if (-not (Test-Path -LiteralPath $qtWidgets -PathType Leaf)) {
	throw "Deployed Qt6Widgets.dll missing in $AppDir. Run 'python scripts\build.py' so windeployqt stages Qt 6."
}
$qwindowsApp = Join-Path $AppDir 'platforms\qwindows.dll'
if (-not (Test-Path -LiteralPath $qwindowsApp -PathType Leaf)) {
	throw "Deployed platforms\qwindows.dll missing in $AppDir. Run 'python scripts\build.py' (windeployqt) before building the MSI."
}

$changelogSrc = Join-Path $repoRoot 'assets\full-changelog.html'
$defaultArtSrc = Join-Path $repoRoot 'assets\default-album-art.png'
$licenseSrc = Join-Path $repoRoot 'LICENSE'
$noticeSrc = Join-Path $repoRoot 'NOTICE'
$tpLicDir = Join-Path $repoRoot 'third_party\licenses'
$lzmaLicSrc = Join-Path $tpLicDir 'liblzma-COPYING.0BSD.txt'
$lgplLicSrc = Join-Path $tpLicDir 'LGPL-3.0.txt'
$gplLicSrc = Join-Path $tpLicDir 'GPL-3.0.txt'
$qtNoticeSrc = Join-Path $tpLicDir 'Qt6-LGPL-NOTICE.txt'
$hwinfoMitSrc = Join-Path $tpLicDir 'lfreist-hwinfo-MIT.txt'
$pciIdsLicSrc = Join-Path $repoRoot 'third_party\hwinfo\PCI-IDS-LICENSE.txt'
$pciIdsSourceSrc = $null
foreach ($pciCand in @(
	(Join-Path $repoRoot 'third_party\hwinfo\prebuilt\licenses\pci.ids-source.txt'),
	(Join-Path $AppDir 'licenses\pci.ids-source.txt'),
	(Join-Path $AppDir '_hwinfo_stage\_deps\hwinfo-src\data\pci.ids')
)) {
	if (Test-Path -LiteralPath $pciCand -PathType Leaf) {
		$pciIdsSourceSrc = $pciCand
		break
	}
}
if (-not $pciIdsSourceSrc) {
	$hwBuilder = Join-Path $repoRoot 'third_party\hwinfo\build_hwinfo.py'
	$pyExe = Join-Path $repoRoot '.windows-build-venv\Scripts\python.exe'
	if (-not (Test-Path -LiteralPath $pyExe -PathType Leaf)) { $pyExe = 'python' }
	& $pyExe $hwBuilder --build-dir (Join-Path $AppDir '_hwinfo_stage') --output-dir (Join-Path $repoRoot 'third_party\hwinfo\prebuilt')
	if ($LASTEXITCODE -ne 0) {
		throw 'Failed to generate pci.ids-source.txt via third_party\hwinfo\build_hwinfo.py.'
	}
	$pciIdsSourceSrc = Join-Path $repoRoot 'third_party\hwinfo\prebuilt\licenses\pci.ids-source.txt'
}
foreach ($req in @($changelogSrc, $defaultArtSrc, $licenseSrc, $noticeSrc, $lzmaLicSrc, $lgplLicSrc, $gplLicSrc, $qtNoticeSrc,
                   $hwinfoMitSrc, $pciIdsLicSrc, $pciIdsSourceSrc)) {
	if (-not (Test-Path -LiteralPath $req -PathType Leaf)) {
		throw "Required packaging resource or license notice missing: $req"
	}
}

if (-not (Test-Path -LiteralPath $wix)) {
	throw "WiX CLI not found: $wix. Install it with 'dotnet tool install --global wix --version 5.0.2'."
}
if (-not $env:DOTNET_ROOT -or -not (Test-Path -LiteralPath (Join-Path $env:DOTNET_ROOT 'dotnet.exe') -PathType Leaf)) {
	$repoDrive = Split-Path -Qualifier $repoRoot
	foreach ($dotnetCand in @(
		$(if ($repoDrive) { Join-Path "$repoDrive\" 'dotnet' }),
		'F:\dotnet',
		'C:\Program Files\dotnet'
	)) {
		if ($dotnetCand -and (Test-Path -LiteralPath (Join-Path $dotnetCand 'dotnet.exe') -PathType Leaf)) {
			$env:DOTNET_ROOT = $dotnetCand
			if (($env:PATH -split ';') -notcontains $dotnetCand) {
				$env:PATH = "$dotnetCand;$env:PATH"
			}
			break
		}
	}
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

foreach ($binName in @('7ZLAF-Studio.exe', '7zlaf_core.dll', '7zlaf-cli.exe')) {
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
$qwindowsStage = Join-Path $stageDir 'platforms\qwindows.dll'
if (-not (Test-Path -LiteralPath $qwindowsStage -PathType Leaf)) {
	New-Item -ItemType Directory -Path (Join-Path $stageDir 'platforms') -Force | Out-Null
	Copy-Item -LiteralPath $qwindowsApp -Destination $qwindowsStage
}
if (-not (Test-Path -LiteralPath $qwindowsStage -PathType Leaf)) {
	$repoDrive = Split-Path -Qualifier $repoRoot
	foreach ($qtRoot in @(
		$(if ($env:QT_ROOT_DIR) { $env:QT_ROOT_DIR }),
		$(if ($env:CMAKE_PREFIX_PATH) { ($env:CMAKE_PREFIX_PATH -split ';' | Select-Object -First 1) }),
		$(if ($repoDrive) { Join-Path "$repoDrive\" 'Qt' }),
		'F:\Qt',
		'C:\Qt'
	)) {
		if (-not $qtRoot) { continue }
		$qtCand = Join-Path $qtRoot 'plugins\platforms\qwindows.dll'
		if (-not (Test-Path -LiteralPath $qtCand -PathType Leaf)) {
			$found = Get-ChildItem -LiteralPath $qtRoot -Recurse -Filter 'qwindows.dll' -ErrorAction SilentlyContinue |
				Where-Object { $_.FullName -match 'plugins[\\/]platforms[\\/]qwindows\.dll$' } |
				Select-Object -First 1
			if ($found) { $qtCand = $found.FullName }
		}
		if (Test-Path -LiteralPath $qtCand -PathType Leaf) {
			Copy-Item -LiteralPath $qtCand -Destination $qwindowsStage
			break
		}
	}
}
if (-not (Test-Path -LiteralPath $qwindowsStage -PathType Leaf)) {
	throw "MSI stage is missing platforms\qwindows.dll after copying from $AppDir and Qt SDK. GUI installs cannot start without it."
}
$offscreenCand = Join-Path $stageDir 'platforms\qoffscreen.dll'
if (Test-Path -LiteralPath $offscreenCand -PathType Leaf) {
	Remove-Item -LiteralPath $offscreenCand -Force
}
if (Test-Path -LiteralPath $offscreenCand -PathType Leaf) {
	throw 'Failed to strip platforms\qoffscreen.dll from MSI stage; only qwindows must ship for end users.'
}

Copy-Item -LiteralPath $changelogSrc -Destination (Join-Path $stageDir 'full-changelog.html')
Copy-Item -LiteralPath $defaultArtSrc -Destination (Join-Path $stageDir 'default-album-art.png')
$licOut = Join-Path $stageDir 'licenses'
New-Item -ItemType Directory -Path $licOut -Force | Out-Null
Copy-Item -LiteralPath $licenseSrc -Destination (Join-Path $licOut 'LICENSE.txt')
Copy-Item -LiteralPath $noticeSrc -Destination (Join-Path $licOut 'NOTICE.txt')
Copy-Item -LiteralPath $lzmaLicSrc -Destination (Join-Path $licOut 'liblzma-COPYING.0BSD.txt')
Copy-Item -LiteralPath $lgplLicSrc -Destination (Join-Path $licOut 'LGPL-3.0.txt')
Copy-Item -LiteralPath $gplLicSrc -Destination (Join-Path $licOut 'GPL-3.0.txt')
Copy-Item -LiteralPath $qtNoticeSrc -Destination (Join-Path $licOut 'Qt6-LGPL-NOTICE.txt')
Copy-Item -LiteralPath $hwinfoMitSrc -Destination (Join-Path $licOut 'lfreist-hwinfo-MIT.txt')
Copy-Item -LiteralPath $pciIdsLicSrc -Destination (Join-Path $licOut 'PCI-IDS-LICENSE.txt')
Copy-Item -LiteralPath $pciIdsSourceSrc -Destination (Join-Path $licOut 'pci.ids-source.txt')

$sbomDir = $null
$buildLicDir = Join-Path $AppDir 'licenses'
if ((Test-Path -LiteralPath $buildLicDir -PathType Container) -and (Get-ChildItem -LiteralPath $buildLicDir -Filter 'qtbase-*.spdx' -File -ErrorAction SilentlyContinue)) {
	$sbomDir = $buildLicDir
}
if (-not $sbomDir) {
	$repoDrive = Split-Path -Qualifier $repoRoot
	foreach ($qtRoot in @(
		$(if ($env:QT_ROOT_DIR) { $env:QT_ROOT_DIR }),
		$(if ($repoDrive) { Join-Path "$repoDrive\" 'Qt' }),
		'F:\Qt',
		'C:\Qt'
	)) {
		if (-not $qtRoot -or -not (Test-Path -LiteralPath $qtRoot -PathType Container)) { continue }
		if (Test-Path -LiteralPath (Join-Path $qtRoot 'sbom') -PathType Container) {
			$sbomDir = Join-Path $qtRoot 'sbom'
			break
		}
		$foundSbom = Get-ChildItem -LiteralPath $qtRoot -Recurse -Directory -Filter 'sbom' -ErrorAction SilentlyContinue |
			Where-Object { $_.FullName -match 'msvc.*_64\\sbom$' } |
			Sort-Object FullName -Descending |
			Select-Object -First 1
		if ($foundSbom) {
			$sbomDir = $foundSbom.FullName
			break
		}
	}
}
if (-not $sbomDir) {
	throw 'Qt 6 SPDX SBOM attribution directory (qtbase-*.spdx) not found. Ensure Qt 6 SDK sbom files or build\licenses are present.'
}
$deployedQtVer = $null
$qtCoreDll = Join-Path $stageDir 'Qt6Core.dll'
if (Test-Path -LiteralPath $qtCoreDll -PathType Leaf) {
	$vi = (Get-Item -LiteralPath $qtCoreDll).VersionInfo
	if ($vi.FileMajorPart -ge 6) {
		$deployedQtVer = "$($vi.FileMajorPart).$($vi.FileMinorPart).$($vi.FileBuildPart)"
	}
}
$spdxModules = @('qtbase-', 'qtimageformats-', 'qtsvg-')
if (Test-Path -LiteralPath (Join-Path $stageDir 'translations') -PathType Container) {
	$spdxModules += 'qttranslations-'
}
foreach ($spdxMod in $spdxModules) {
	$matched = @(Get-ChildItem -LiteralPath $sbomDir -Filter "$spdxMod*.spdx" -File | Where-Object { $_.Name -notlike '*.source.spdx' })
	if ($matched.Count -eq 0) {
		throw "Missing Qt 6 SPDX attribution file matching $spdxMod*.spdx in $sbomDir"
	}
	$exact = $null
	if ($deployedQtVer) {
		$exact = $matched | Where-Object { $_.Name -eq "$spdxMod$deployedQtVer.spdx" } | Select-Object -First 1
	}
	if (-not $exact) {
		$exact = $matched | Sort-Object {
			if ($_.BaseName -match '(\d+\.\d+\.\d+)$') { [version]$Matches[1] } else { [version]'0.0.0' }
		} -Descending | Select-Object -First 1
	}
	Copy-Item -LiteralPath $exact.FullName -Destination (Join-Path $licOut $exact.Name)
}

if (-not $OutputPath) {
	$OutputPath = Join-Path $root 'dist\7ZLAF-Studio-0.0.6.1-beta5-x64.msi'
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
