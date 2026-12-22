<#
.SYNOPSIS
    Non-destructive unit & smoke tests for 7ZLAF-Studio-Uninstall.ps1.
#>
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$here = $PSScriptRoot
$scriptPath = Join-Path $here '7ZLAF-Studio-Uninstall.ps1'
if (-not (Test-Path -LiteralPath $scriptPath -PathType Leaf)) {
    throw "Missing uninstaller script: $scriptPath"
}

function Assert-True([bool]$Condition, [string]$Message) {
    if (-not $Condition) {
        throw "Assertion failed: $Message"
    }
}

# 1. PowerShell AST parse check (0 syntax errors)
$tokens = $null
$parseErrors = $null
$null = [System.Management.Automation.Language.Parser]::ParseFile($scriptPath, [ref]$tokens, [ref]$parseErrors)
Assert-True ($parseErrors.Count -eq 0) ("PowerShell parse errors in 7ZLAF-Studio-Uninstall.ps1: " + (($parseErrors | ForEach-Object { $_.Message }) -join '; '))

# 2. Static hygiene check (no obfuscation, dynamic code execution, or P/Invoke)
$rawText = Get-Content -LiteralPath $scriptPath -Raw -Encoding UTF8
$forbiddenPatterns = @(
    ('Invoke-' + 'Expression'),
    ('\biex\b'),
    ('Encoded' + 'Command'),
    ('Add-' + 'Type'),
    ('Dll' + 'Import'),
    ('Terminate' + 'Process'),
    ('PROCESS_' + 'TERMINATE'),
    ('CREATE_NO_' + 'WINDOW')
)
foreach ($pat in $forbiddenPatterns) {
    Assert-True ($rawText -notmatch $pat) "Forbidden pattern '$pat' found in 7ZLAF-Studio-Uninstall.ps1"
}

# 3. Dot-source pure helper functions and test ConvertTo-PackedGuid / ConvertFrom-PackedGuid
. $scriptPath

Assert-True ((ConvertTo-PackedGuid '{6C9F0F19-76AF-4B10-8AE5-14654E2CB56C}') -eq '91F0F9C6FA6701B4A85E4156E4C25BC6') 'pack MSI UpgradeCode'
Assert-True ((ConvertTo-PackedGuid '6c9f0f19-76af-4b10-8ae5-14654e2cb56c') -eq '91F0F9C6FA6701B4A85E4156E4C25BC6') 'pack lowercase GUID without braces'
Assert-True ((ConvertFrom-PackedGuid '91F0F9C6FA6701B4A85E4156E4C25BC6') -eq '{6C9F0F19-76AF-4B10-8AE5-14654E2CB56C}') 'unpack MSI UpgradeCode'

$beta4 = ConvertFrom-PackedGuid '3ADEA68FD65F20044BDF5B45D5ED5BEB'
Assert-True ($beta4 -eq '{F86AEDA3-F56D-4002-B4FD-B5545DDEB5BE}') 'unpack beta4 ProductCode'
Assert-True ((ConvertTo-PackedGuid $beta4) -eq '3ADEA68FD65F20044BDF5B45D5ED5BEB') 'round-trip beta4 ProductCode'

Assert-True ($null -eq (ConvertFrom-PackedGuid '91F0F9C6FA6701B4A85E4156E4C25BC')) 'reject 31 hex digits'
Assert-True ($null -eq (ConvertFrom-PackedGuid '91F0F9C6FA6701B4A85E4156E4C25BCZ')) 'reject non-hex'
Assert-True ((ConvertTo-CanonicalGuid 'a7e4c2b1-9f38-4d6a-b1e0-2c8f5a91d473') -eq '{A7E4C2B1-9F38-4D6A-B1E0-2C8F5A91D473}') 'canonicalize GUID'
Assert-True ($null -eq (ConvertTo-CanonicalGuid '{A7E4C2B1-9F38-4D6A-B1E0-2C8F5A91D47}')) 'reject short GUID'

# 4. Regression tests for Start-Process path quoting (spaces, trailing backslashes, and [brackets])
Assert-True ((Format-ProcessArg 'simple') -eq 'simple') 'Format-ProcessArg leaves simple token unquoted'
Assert-True ((Format-ProcessArg 'C:\Users\Jane Doe\file.log') -eq '"C:\Users\Jane Doe\file.log"') 'Format-ProcessArg quotes path with spaces'
Assert-True ((Format-ProcessArg 'C:\Users\Jane Doe\dir\') -eq '"C:\Users\Jane Doe\dir\\"') 'Format-ProcessArg escapes trailing backslash'

$msiArgs = @(Get-MsiUninstallArgumentList -ProductCode '{11111111-2222-3333-4444-555555555555}' -LogPath 'C:\Users\Jane Doe\AppData\Local\Temp\7zlaf-uninstall-msi.log')
Assert-True ($msiArgs[-1] -eq '"C:\Users\Jane Doe\AppData\Local\Temp\7zlaf-uninstall-msi.log"') 'Get-MsiUninstallArgumentList quotes spaced MSI log path'

$elevArgs = @(Get-SelfElevationArgumentList -ScriptPath 'C:\Users\Jane Doe\space [dir] test\7ZLAF-Studio-Uninstall.ps1' -DoYes $true -DoPurge $false -DoAllUsers $true)
$fileIdx = [Array]::IndexOf($elevArgs, '-File')
Assert-True ($fileIdx -ge 0 -and $elevArgs[$fileIdx + 1] -eq '"C:\Users\Jane Doe\space [dir] test\7ZLAF-Studio-Uninstall.ps1"') 'Get-SelfElevationArgumentList quotes spaced/[bracketed] script path'
Assert-True ($elevArgs -contains '-Yes') 'Get-SelfElevationArgumentList includes -Yes'
Assert-True ($elevArgs -contains '-AllUsers') 'Get-SelfElevationArgumentList includes -AllUsers'
Assert-True ($elevArgs -notcontains '-Purge') 'Get-SelfElevationArgumentList omits -Purge when false'

# 5. Subprocess CLI smoke tests (-Version, -Help, unknown option, -DryRun -Yes)
$pwshExe = (Get-Process -Id $PID).Path
if ([string]::IsNullOrWhiteSpace($pwshExe)) { $pwshExe = 'powershell.exe' }

function Invoke-Cli([string[]]$CliArgs) {
    $prevErr = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $out = & $pwshExe -NoProfile -ExecutionPolicy Bypass -File $scriptPath @CliArgs 2>&1
        $rc = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $prevErr
    }
    return @{ Code = $rc; Output = (($out | ForEach-Object { [string]$_ }) -join "`n") }
}

$verRes = Invoke-Cli @('-Version')
Assert-True ($verRes.Code -eq 0) "-Version exited $($verRes.Code)"
Assert-True ($verRes.Output -match '7ZLAF-Studio-Uninstall 0\.0\.6\.2-b2') "-Version output unexpected: $($verRes.Output)"

$verAliasRes = Invoke-Cli @('--version')
Assert-True ($verAliasRes.Code -eq 0) "--version exited $($verAliasRes.Code)"
Assert-True ($verAliasRes.Output -match '7ZLAF-Studio-Uninstall 0\.0\.6\.2-b2') "--version output unexpected: $($verAliasRes.Output)"

$helpRes = Invoke-Cli @('-Help')
Assert-True ($helpRes.Code -eq 0) "-Help exited $($helpRes.Code)"
Assert-True ($helpRes.Output -match '-DryRun') "-Help missing -DryRun"
Assert-True ($helpRes.Output -match '-Purge') "-Help missing -Purge"
Assert-True ($helpRes.Output -match '-UI') "-Help missing -UI"
Assert-True ($helpRes.Output -match '-NoUI') "-Help missing -NoUI"
Assert-True ($helpRes.Output -match 'F1') "-Help missing menu keys"

$badRes = Invoke-Cli @('--bogus-unknown-flag')
Assert-True ($badRes.Code -eq 2) "Unknown option expected exit 2, got $($badRes.Code)"

# Run -DryRun -Yes and Start-Process -Version from a directory with spaces and [brackets]
$origTemp = $env:TEMP
$origTmp = $env:TMP
$tempTestDir = Join-Path ([System.IO.Path]::GetTempPath()) ("zlaf ps1 test " + [Guid]::NewGuid().ToString('N'))
$spacedScriptDir = Join-Path $tempTestDir 'space [dir] test'
New-Item -ItemType Directory -Path $spacedScriptDir -Force | Out-Null
try {
    $env:TEMP = $tempTestDir
    $env:TMP = $tempTestDir
    $dryRes = Invoke-Cli @('-DryRun', '-Yes')
    Assert-True ($dryRes.Code -eq 0) "-DryRun -Yes exited $($dryRes.Code): $($dryRes.Output)"
    $logFile = Join-Path $tempTestDir '7zlaf-uninstall.log'
    Assert-True (Test-Path -LiteralPath $logFile -PathType Leaf) "Expected log file not created: $logFile"
    $logText = Get-Content -LiteralPath $logFile -Raw -Encoding UTF8
    Assert-True ($logText -match '7ZLAF-Studio-Uninstall 0\.0\.6\.2-b2') 'Log missing version header'

    $copiedScript = Join-Path $spacedScriptDir '7ZLAF-Studio-Uninstall.ps1'
    Copy-Item -LiteralPath $scriptPath -Destination $copiedScript -Force

    $spVerArgs = (@(Get-SelfElevationArgumentList -ScriptPath $copiedScript -DoYes $false -DoPurge $false -DoAllUsers $false) + @('-Version')) -join ' '
    $spVerOut = Join-Path $tempTestDir 'sp-version.out'
    $spVerProc = Start-Process -FilePath $pwshExe -ArgumentList $spVerArgs -RedirectStandardOutput $spVerOut -Wait -PassThru -NoNewWindow
    Assert-True ($spVerProc.ExitCode -eq 0) "Start-Process -Version from spaced/[bracketed] path exited $($spVerProc.ExitCode)"
    Assert-True ((Get-Content -LiteralPath $spVerOut -Raw -Encoding UTF8) -match '7ZLAF-Studio-Uninstall 0\.0\.6\.2-b2') 'Start-Process -Version output mismatch'

    $spDryArgs = (@(Get-SelfElevationArgumentList -ScriptPath $copiedScript -DoYes $true -DoPurge $false -DoAllUsers $false) + @('-DryRun')) -join ' '
    $spDryProc = Start-Process -FilePath $pwshExe -ArgumentList $spDryArgs -Wait -PassThru -NoNewWindow
    Assert-True ($spDryProc.ExitCode -eq 0) "Start-Process -DryRun -Yes from spaced/[bracketed] path exited $($spDryProc.ExitCode)"
} finally {
    $env:TEMP = $origTemp
    $env:TMP = $origTmp
    Remove-Item -LiteralPath $tempTestDir -Recurse -Force -ErrorAction SilentlyContinue
}

Write-Output 'test_uninstall.ps1: all checks passed.'
