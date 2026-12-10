param(
	[string]$MsiPath,
	[string]$OutputPath,
	[string]$VcRedistPath,
	[string]$VcRedistUrl = 'https://aka.ms/vs/17/release/vc_redist.x64.exe',
	[switch]$SkipMsiBuild
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$repoRoot = Split-Path -Parent (Split-Path -Parent $root)
$wix = Join-Path $HOME '.dotnet\tools\wix.exe'

if (-not (Test-Path -LiteralPath $wix -PathType Leaf)) {
	throw "WiX CLI not found: $wix. Install with 'dotnet tool install --global wix --version 5.0.2'."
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

function Ensure-WixExtension([string]$Id, [string]$Version = '5.0.2') {
	$dll = Join-Path $root ".wix\extensions\$Id\$Version\wixext5\$Id.dll"
	if (-not (Test-Path -LiteralPath $dll -PathType Leaf)) {
		Write-Host "Adding WiX extension $Id/$Version ..."
		Push-Location $root
		try {
			& $wix extension add "$Id/$Version"
			if ($LASTEXITCODE -ne 0) {
				throw "Failed to add WiX extension $Id/$Version"
			}
		}
		finally {
			Pop-Location
		}
	}
	if (-not (Test-Path -LiteralPath $dll -PathType Leaf)) {
		throw "WiX extension DLL missing after install: $dll"
	}
	return $dll
}

$balExt = Ensure-WixExtension 'WixToolset.BootstrapperApplications.wixext'
$utilExt = Ensure-WixExtension 'WixToolset.Util.wixext'

if (-not $MsiPath) {
	$MsiPath = Join-Path $root 'dist\7ZLAF-Studio-0.0.6.1-beta1-cpp-x64.msi'
}
$MsiPath = [System.IO.Path]::GetFullPath($MsiPath)

if (-not $SkipMsiBuild -or -not (Test-Path -LiteralPath $MsiPath -PathType Leaf)) {
	Write-Host "Building MSI via build_msi.ps1 ..."
	& (Join-Path $root 'build_msi.ps1') -OutputPath $MsiPath
}

if (-not (Test-Path -LiteralPath $MsiPath -PathType Leaf)) {
	throw "MSI not found: $MsiPath"
}

$redistDir = Join-Path $root 'build\redist'
New-Item -ItemType Directory -Path $redistDir -Force | Out-Null
if (-not $VcRedistPath) {
	$VcRedistPath = Join-Path $redistDir 'VC_redist.x64.exe'
}
$VcRedistPath = [System.IO.Path]::GetFullPath($VcRedistPath)

if (-not (Test-Path -LiteralPath $VcRedistPath -PathType Leaf) -or ((Get-Item -LiteralPath $VcRedistPath).Length -lt 1MB)) {
	Write-Host "Downloading Microsoft VC++ 2015–2022 Redistributable (x64) ..."
	Write-Host "  $VcRedistUrl"
	Invoke-WebRequest -Uri $VcRedistUrl -OutFile $VcRedistPath -UseBasicParsing
}
$redistHash = (Get-FileHash -LiteralPath $VcRedistPath -Algorithm SHA256).Hash
Write-Host ("VC_redist.x64.exe SHA256=" + $redistHash)
Set-Content -LiteralPath (Join-Path $redistDir 'VC_redist.x64.exe.sha256') -Value $redistHash -Encoding ascii

if (-not $OutputPath) {
	$OutputPath = Join-Path $root 'dist\7ZLAF-Studio-0.0.6.1-beta1-cpp-x64-Setup.exe'
}
$OutputPath = [System.IO.Path]::GetFullPath($OutputPath)
New-Item -ItemType Directory -Path (Split-Path -Parent $OutputPath) -Force | Out-Null

$msiDir = Split-Path -Parent $MsiPath
$intermediate = Join-Path $root 'build\bundle-intermediate'
if (Test-Path -LiteralPath $intermediate) {
	Remove-Item -LiteralPath $intermediate -Recurse -Force
}
New-Item -ItemType Directory -Path $intermediate -Force | Out-Null

# Copy redist next to bind path name expected by the bundle (file name only).
$bindRedist = Join-Path $redistDir 'VC_redist.x64.exe'
if ($VcRedistPath -ne $bindRedist) {
	Copy-Item -LiteralPath $VcRedistPath -Destination $bindRedist -Force
}

Push-Location $root
try {
	& $wix build 'build_bundle.wxs' `
		-ext $balExt `
		-ext $utilExt `
		-bindpath "RedistDir=$redistDir" `
		-bindpath "MsiDir=$msiDir" `
		-intermediatefolder $intermediate `
		-o $OutputPath
	$bundleExit = $LASTEXITCODE
}
finally {
	Pop-Location
}
if ($bundleExit -ne 0) {
	throw 'WiX failed to build the Setup.exe Burn bootstrapper.'
}

Write-Output "Built MSI:   $MsiPath"
Write-Output "Built Setup: $OutputPath"
Write-Output "VC Redist:   $bindRedist"
Write-Output "VC SHA256:   $redistHash"
