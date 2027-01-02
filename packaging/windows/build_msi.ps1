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
$uninstallScriptName = '7ZLAF-Studio-Uninstall.ps1'
$uninstallScriptSrc = Join-Path $root ('uninstall\' + $uninstallScriptName)
$qtWidgets = Join-Path $AppDir 'Qt6Widgets.dll'
$isQtBuild = Test-Path -LiteralPath $qtWidgets -PathType Leaf
$slintDlls = @(Get-ChildItem -LiteralPath $AppDir -Filter 'slint*.dll' -File -ErrorAction SilentlyContinue)
$slintLicCand = Join-Path $AppDir 'licenses\Slint-Royalty-Free-2.0.txt'
$isSlintBuild = ($slintDlls.Count -gt 0) -or (Test-Path -LiteralPath $slintLicCand -PathType Leaf)
if ($isQtBuild -and $isSlintBuild) {
	throw "Ambiguous Studio payload in ${AppDir}: both Qt6Widgets.dll and Slint markers present. Rebuild a single UI before packaging."
}
if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) {
	throw "Native C++23 Studio application build not found: $exe. Run 'python scripts\build.py --test' first."
}
if (-not (Test-Path -LiteralPath $coreDll -PathType Leaf)) {
	throw "Native C11/C++23 core DLL missing: $coreDll. Rebuild via 'python scripts\build.py --test'."
}
if (-not (Test-Path -LiteralPath $uninstallScriptSrc -PathType Leaf)) {
	throw "Cleanup utility script missing: $uninstallScriptSrc."
}
$qwindowsApp = Join-Path $AppDir 'platforms\qwindows.dll'
if ($isQtBuild -and -not (Test-Path -LiteralPath $qwindowsApp -PathType Leaf)) {
	throw "Deployed platforms\qwindows.dll missing in $AppDir. Run 'python scripts\build.py --ui qt' (windeployqt) before building a Qt MSI."
}

$changelogSrc = Join-Path $repoRoot 'assets\full-changelog.html'
$defaultArtSrc = Join-Path $repoRoot 'assets\default-album-art.png'
$licenseSrc = Join-Path $repoRoot 'LICENSE'
$noticeSrc = Join-Path $repoRoot 'NOTICE'
$tpLicDir = Join-Path $repoRoot 'third_party\licenses'
$pandacoLicSrc = Join-Path $tpLicDir 'libbamboozmr-MIT.txt'
$sdkPubDomLicSrc = Join-Path $tpLicDir 'lzma-sdk-26.07-PUBLIC-DOMAIN.txt'
$slintLicSrc = Join-Path $tpLicDir 'Slint-Royalty-Free-2.0.txt'
$lgplLicSrc = Join-Path $tpLicDir 'LGPL-3.0.txt'
$gplLicSrc = Join-Path $tpLicDir 'GPL-3.0.txt'
$qtNoticeSrc = Join-Path $tpLicDir 'Qt6-LGPL-NOTICE.txt'
$hwinfoMitSrc = Join-Path $tpLicDir 'lfreist-hwinfo-MIT.txt'
$svgRepoMitSrc = Join-Path $tpLicDir 'SVGRepo-Orchid-MIT.txt'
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
$requiredBaseLics = @($changelogSrc, $defaultArtSrc, $licenseSrc, $noticeSrc, $pandacoLicSrc, $sdkPubDomLicSrc, $hwinfoMitSrc, $svgRepoMitSrc, $pciIdsLicSrc, $pciIdsSourceSrc)
if ($isQtBuild) {
	$requiredBaseLics += @($lgplLicSrc, $gplLicSrc, $qtNoticeSrc)
} else {
	# Default ship UI is Slint RF; require AboutSlint notice for non-Qt MSI stages.
	$requiredBaseLics += @($slintLicSrc)
	if (-not $isSlintBuild) {
		Write-Warning "No Slint DLL/license markers detected in $AppDir; packaging will still require Slint-Royalty-Free-2.0.txt (default ship UI)."
	}
}
foreach ($req in $requiredBaseLics) {
	if (-not (Test-Path -LiteralPath $req -PathType Leaf)) {
		throw "Required packaging resource or license notice missing: $req"
	}
}

if (-not (Test-Path -LiteralPath $wix)) {
	throw "WiX CLI not found: $wix. Install it with 'dotnet tool install --global wix --version 5.0.2'."
}
$hasValidDotnetRoot = $false
if ($env:DOTNET_ROOT -and (Test-Path -LiteralPath $env:DOTNET_ROOT -PathType Container)) {
	$hasValidDotnetRoot = Test-Path -LiteralPath (Join-Path $env:DOTNET_ROOT 'dotnet.exe') -PathType Leaf
}
if (-not $hasValidDotnetRoot) {
	$repoDrive = Split-Path -Qualifier $repoRoot
	foreach ($dotnetCand in @(
		$(if ($repoDrive -and (Test-Path -LiteralPath "$repoDrive\" -PathType Container)) { Join-Path "$repoDrive\" 'dotnet' }),
		'F:\dotnet',
		'C:\Program Files\dotnet'
	)) {
		if ($dotnetCand -and (Test-Path -LiteralPath $dotnetCand -PathType Container) -and (Test-Path -LiteralPath (Join-Path $dotnetCand 'dotnet.exe') -PathType Leaf)) {
			$env:DOTNET_ROOT = $dotnetCand
			if (($env:PATH -split ';') -notcontains $dotnetCand) {
				$env:PATH = "$dotnetCand;$env:PATH"
			}
			break
		}
	}
}
$uiExtension = $null
foreach ($extCand in @(
	(Join-Path $root '.wix\extensions\WixToolset.UI.wixext\5.0.2\wixext5\WixToolset.UI.wixext.dll'),
	(Join-Path $HOME '.wix\extensions\WixToolset.UI.wixext\5.0.2\wixext5\WixToolset.UI.wixext.dll')
)) {
	if (Test-Path -LiteralPath $extCand -PathType Leaf) {
		$uiExtension = $extCand
		break
	}
}
if (-not $uiExtension) {
	throw "WiX UI extension 5.0.2 not found. Run: wix extension add -g WixToolset.UI.wixext/5.0.2"
}

$stageDir = Join-Path $root 'build\msi-stage'
if (Test-Path -LiteralPath $stageDir) {
	Remove-Item -LiteralPath $stageDir -Recurse -Force
}
New-Item -ItemType Directory -Path $stageDir -Force | Out-Null

# 7ZLAF-Studio-Uninstall.ps1 is intentionally excluded from msi-stage / cab1.cab and shipped standalone beside the MSI.
foreach ($binName in @('7ZLAF-Studio.exe', '7zlaf_core.dll', '7zlaf-cli.exe')) {
	$cand = Join-Path $AppDir $binName
	if (Test-Path -LiteralPath $cand -PathType Leaf) {
		Copy-Item -LiteralPath $cand -Destination $stageDir
	}
}
if ($isQtBuild) {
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
		throw "MSI stage is missing platforms\qwindows.dll after copying from $AppDir."
	}
	$offscreenCand = Join-Path $stageDir 'platforms\qoffscreen.dll'
	if (Test-Path -LiteralPath $offscreenCand -PathType Leaf) {
		Remove-Item -LiteralPath $offscreenCand -Force
	}
} elseif ($isSlintBuild) {
	# Allow Slint runtime DLLs (slint*.dll and any other TARGET_RUNTIME_DLLS beside VC++ CRT).
	Get-ChildItem -LiteralPath $AppDir -Filter 'slint*.dll' -File -ErrorAction SilentlyContinue | ForEach-Object {
		Copy-Item -LiteralPath $_.FullName -Destination $stageDir
	}
}

Copy-Item -LiteralPath $changelogSrc -Destination (Join-Path $stageDir 'full-changelog.html')
Copy-Item -LiteralPath $defaultArtSrc -Destination (Join-Path $stageDir 'default-album-art.png')
$licOut = Join-Path $stageDir 'licenses'
New-Item -ItemType Directory -Path $licOut -Force | Out-Null
Copy-Item -LiteralPath $licenseSrc -Destination (Join-Path $licOut 'LICENSE.txt')
Copy-Item -LiteralPath $noticeSrc -Destination (Join-Path $licOut 'NOTICE.txt')
Copy-Item -LiteralPath $pandacoLicSrc -Destination (Join-Path $licOut 'libbamboozmr-MIT.txt')
Copy-Item -LiteralPath $sdkPubDomLicSrc -Destination (Join-Path $licOut 'lzma-sdk-26.07-PUBLIC-DOMAIN.txt')
Copy-Item -LiteralPath $hwinfoMitSrc -Destination (Join-Path $licOut 'lfreist-hwinfo-MIT.txt')
Copy-Item -LiteralPath $svgRepoMitSrc -Destination (Join-Path $licOut 'SVGRepo-Orchid-MIT.txt')
Copy-Item -LiteralPath $pciIdsLicSrc -Destination (Join-Path $licOut 'PCI-IDS-LICENSE.txt')
Copy-Item -LiteralPath $pciIdsSourceSrc -Destination (Join-Path $licOut 'pci.ids-source.txt')

if ($isQtBuild) {
	Copy-Item -LiteralPath $lgplLicSrc -Destination (Join-Path $licOut 'LGPL-3.0.txt')
	Copy-Item -LiteralPath $gplLicSrc -Destination (Join-Path $licOut 'GPL-3.0.txt')
	Copy-Item -LiteralPath $qtNoticeSrc -Destination (Join-Path $licOut 'Qt6-LGPL-NOTICE.txt')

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
		throw 'Qt 6 SPDX SBOM attribution directory (qtbase-*.spdx) not found.'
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
		$exact = $matched | Sort-Object {
			if ($_.BaseName -match '(\d+\.\d+\.\d+)$') { [version]$Matches[1] } else { [version]'0.0.0' }
		} -Descending | Select-Object -First 1
		Copy-Item -LiteralPath $exact.FullName -Destination (Join-Path $licOut $exact.Name)
	}
} else {
	Copy-Item -LiteralPath $slintLicSrc -Destination (Join-Path $licOut 'Slint-Royalty-Free-2.0.txt')
}

if (-not $OutputPath) {
	$OutputPath = Join-Path $root 'dist\7ZLAF-Studio-0.0.7.0-b4-x64.msi'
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

# Release asset beside the MSI: run it to clear leftover installs before a downgrade.
$distDir = Split-Path -Parent $OutputPath
$staleUninstallExe = Join-Path $distDir '7ZLAF-Studio-Uninstall.exe'
if (Test-Path -LiteralPath $staleUninstallExe -PathType Leaf) {
	Remove-Item -LiteralPath $staleUninstallExe -Force
}
$uninstallAsset = Join-Path $distDir $uninstallScriptName
Copy-Item -LiteralPath $uninstallScriptSrc -Destination $uninstallAsset -Force

Write-Output "Built: $OutputPath"
Write-Output "Cleanup utility: $uninstallAsset"
