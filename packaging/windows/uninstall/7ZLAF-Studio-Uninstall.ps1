<#
.SYNOPSIS
    Cleanup utility for 7ZLAF Studio on Windows.

.DESCRIPTION
    Uninstalls every registered 7ZLAF Studio Windows Installer (MSI) package via
    msiexec.exe, cleans orphaned Windows Installer registry registrations for
    the 7ZLAF Studio UpgradeCode / ProductCodes so any version (including an older
    release) installs cleanly, and removes leftover Start Menu / Desktop shortcuts.

    Only keys belonging to the 7ZLAF Studio MSI UpgradeCode, legacy Burn bundle
    UpgradeCode, or products named "7ZLAF Studio*" published by "TenPandaBNM"
    are touched. User music files and saved settings are preserved unless -Purge
    is specified.
#>
[CmdletBinding()]
param(
    [switch]$DryRun,
    [switch]$Yes,
    [switch]$Purge,
    [switch]$AllUsers,
    [switch]$UI,
    [switch]$NoUI,
    [switch]$Version,
    [switch]$Help,
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$RemainingArgs
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$Script:ExitOk = 0
$Script:ExitFailure = 1
$Script:ExitUsage = 2
$Script:ExitRebootRequired = 3010

$Script:ToolVersion = '0.0.6.2-b2'
$Script:ProductNamePrefix = '7ZLAF Studio'
$Script:Manufacturer = 'TenPandaBNM'
$Script:MsiUpgradeCode = '{6C9F0F19-76AF-4B10-8AE5-14654E2CB56C}'
$Script:LegacyBundleUpgradeCode = '{A7E4C2B1-9F38-4D6A-B1E0-2C8F5A91D473}'

$Script:PreferencesSubKey = 'Software\TenPandaBNM\7ZLAFStudio'
$Script:PreferencesParentSubKey = 'Software\TenPandaBNM'
$Script:MachineSid = 'S-1-5-18'
$Script:AppProcessNames = @('7ZLAF-Studio', '7zlaf-cli')

$Script:LogWriter = $null
$Script:LogPath = $null
$Script:ErrorCount = 0
$Script:TallyKeys = 0
$Script:TallyValues = 0
$Script:TallyFiles = 0

function Get-UsageText {
    return @"
Usage: powershell -NoProfile -ExecutionPolicy Bypass -File 7ZLAF-Studio-Uninstall.ps1 [options]

Removes every installed 7ZLAF Studio MSI and leftover Windows Installer
registration so any 7ZLAF Studio MSI (including an older version) installs
cleanly. Requires Administrator rights for actual removal (-DryRun, -Version,
and -Help run without elevation). Settings in HKCU\Software\TenPandaBNM\7ZLAFStudio
and your music files are kept unless -Purge is given.

When run interactively without -Yes, -DryRun or -NoUI, a DOS-style keyboard
menu opens automatically: Up/Down move, Space/Enter select, 1-3 toggle
purge/all-users/test mode, L list exact items, U uninstall (with
confirmation), F1 or ? help, Q/Esc/F10 cancel and exit changing nothing.
Administrator elevation is requested only after you confirm in the menu.

Options:
  -DryRun, --dry-run       Show what would be removed without changing anything.
  -Yes, -y, --yes          Do not ask for confirmation (for unattended use).
  -Purge, --purge          Also delete leftover files in the install folder and
                           saved installer preferences.
  -AllUsers, --all-users   Also clean 7ZLAF Studio registrations of other users.
  -UI, --ui                Open the interactive DOS-style menu (requires a
                           console; not with -Yes).
  -NoUI, --no-ui           Use plain command-line output and the [y/N] prompt
                           instead of the interactive menu.
  -Version, --version      Print the tool version.
  -Help, -h, --help        Show this help.

Exit codes: 0 success, 1 failure, 2 bad arguments, 3010 success (reboot required).
Log file: %TEMP%\7zlaf-uninstall.log
"@
}

function ConvertTo-CanonicalGuid {
    param([string]$Value)
    if ([string]::IsNullOrWhiteSpace($Value)) {
        return $null
    }
    $trimmed = $Value.Trim()
    if ($trimmed -match '^\{?([0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12})\}?$') {
        return ('{' + $Matches[1].ToUpperInvariant() + '}')
    }
    return $null
}

function Invoke-Hex32Scramble {
    param([string]$Hex32)
    # Windows Installer packed GUID layout: reverse groups 1-3, swap nibble pairs in groups 4-5.
    # This permutation is its own inverse.
    $chars = New-Object System.Text.StringBuilder 32
    foreach ($range in @(@(0, 8), @(8, 4), @(12, 4))) {
        $start = $range[0]
        $len = $range[1]
        for ($i = $start + $len - 1; $i -ge $start; $i--) {
            [void]$chars.Append($Hex32[$i])
        }
    }
    for ($i = 16; $i -lt 32; $i += 2) {
        [void]$chars.Append($Hex32[$i + 1])
        [void]$chars.Append($Hex32[$i])
    }
    return $chars.ToString()
}

function ConvertTo-PackedGuid {
    param([string]$Guid)
    $canonical = ConvertTo-CanonicalGuid -Value $Guid
    if (-not $canonical) {
        return $null
    }
    $hex = ($canonical -replace '[^0-9A-Fa-f]', '').ToUpperInvariant()
    if ($hex.Length -ne 32) {
        return $null
    }
    return (Invoke-Hex32Scramble -Hex32 $hex)
}

function ConvertFrom-PackedGuid {
    param([string]$Packed)
    if ([string]::IsNullOrWhiteSpace($Packed)) {
        return $null
    }
    $trimmed = $Packed.Trim()
    if ($trimmed -notmatch '^[0-9A-Fa-f]{32}$') {
        return $null
    }
    $h = Invoke-Hex32Scramble -Hex32 $trimmed.ToUpperInvariant()
    return ('{' + $h.Substring(0, 8) + '-' + $h.Substring(8, 4) + '-' + $h.Substring(12, 4) + '-' + $h.Substring(16, 4) + '-' + $h.Substring(20, 12) + '}')
}

function Open-UninstallLog {
    $tempRoot = if ($env:TEMP) { $env:TEMP } else { [System.IO.Path]::GetTempPath() }
    if (-not (Test-Path -LiteralPath $tempRoot -PathType Container)) {
        New-Item -ItemType Directory -Path $tempRoot -Force | Out-Null
    }
    $Script:LogPath = Join-Path $tempRoot '7zlaf-uninstall.log'
    $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    $Script:LogWriter = New-Object System.IO.StreamWriter($Script:LogPath, $false, $utf8NoBom)
    $Script:LogWriter.AutoFlush = $true
}

function Close-UninstallLog {
    if ($null -ne $Script:LogWriter) {
        try {
            $Script:LogWriter.Flush()
            $Script:LogWriter.Dispose()
        } catch {
        }
        $Script:LogWriter = $null
    }
}

function Write-LogFileLine {
    param([string]$Level, [string]$Message)
    if ($null -eq $Script:LogWriter) {
        return
    }
    $stamp = (Get-Date).ToString('yyyy-MM-dd HH:mm:ss')
    $Script:LogWriter.WriteLine("$stamp $Level $Message")
}

function Write-LogInfo {
    param([string]$Message)
    [Console]::Out.WriteLine($Message)
    Write-LogFileLine -Level 'INFO ' -Message $Message
}

function Write-LogWarn {
    param([string]$Message)
    [Console]::Out.WriteLine("WARNING: $Message")
    Write-LogFileLine -Level 'WARN ' -Message $Message
}

function Write-LogError {
    param([string]$Message)
    $Script:ErrorCount++
    [Console]::Error.WriteLine("ERROR: $Message")
    Write-LogFileLine -Level 'ERROR' -Message $Message
}

function Write-LogDetail {
    param([string]$Message)
    Write-LogFileLine -Level '     ' -Message $Message
}

function Test-IsElevated {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = New-Object Security.Principal.WindowsPrincipal($identity)
    return $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

function Get-CurrentUserSid {
    try {
        return [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
    } catch {
        return ''
    }
}

function Test-IsInteractiveConsole {
    try {
        return (-not [Console]::IsInputRedirected) -and [Environment]::UserInteractive
    } catch {
        return $false
    }
}

function Test-IsOurProduct {
    param([string]$Name, [string]$Publisher)
    if ([string]::IsNullOrWhiteSpace($Name) -or [string]::IsNullOrWhiteSpace($Publisher)) {
        return $false
    }
    return $Name.StartsWith($Script:ProductNamePrefix, [System.StringComparison]::OrdinalIgnoreCase) -and
        $Publisher.Trim().Equals($Script:Manufacturer, [System.StringComparison]::OrdinalIgnoreCase)
}

function Test-PathUnder {
    param([string]$ChildPath, [string]$ParentPath)
    if ([string]::IsNullOrWhiteSpace($ChildPath) -or [string]::IsNullOrWhiteSpace($ParentPath)) {
        return $false
    }
    try {
        $a = [System.IO.Path]::GetFullPath($ChildPath).TrimEnd('\')
        $b = [System.IO.Path]::GetFullPath($ParentPath).TrimEnd('\')
        return $a.Equals($b, [System.StringComparison]::OrdinalIgnoreCase) -or
            $a.StartsWith(($b + '\'), [System.StringComparison]::OrdinalIgnoreCase)
    } catch {
        return $false
    }
}

function Get-LoadedUserSids {
    param([string]$CurrentSid, [bool]$IncludeAllUsers)
    $sids = New-Object System.Collections.Generic.List[string]
    try {
        $hku = [Microsoft.Win32.Registry]::Users
        foreach ($name in $hku.GetSubKeyNames()) {
            if ($name.EndsWith('_Classes', [System.StringComparison]::OrdinalIgnoreCase)) { continue }
            if ($name.Equals('.DEFAULT', [System.StringComparison]::OrdinalIgnoreCase)) { continue }
            if ($IncludeAllUsers -or
                $name.Equals($CurrentSid, [System.StringComparison]::OrdinalIgnoreCase) -or
                $name.Equals($Script:MachineSid, [System.StringComparison]::OrdinalIgnoreCase)) {
                [void]$sids.Add($name)
            }
        }
    } catch {
    }
    if (-not [string]::IsNullOrEmpty($CurrentSid) -and -not $sids.Contains($CurrentSid)) {
        [void]$sids.Add($CurrentSid)
    }
    return $sids.ToArray()
}

function Open-RegistryViewKey {
    param(
        [string]$HiveName,
        [string]$SubKey,
        [bool]$Writable = $false,
        [string]$ViewName = 'Registry64'
    )
    $hive = switch ($HiveName) {
        'HKLM' { [Microsoft.Win32.RegistryHive]::LocalMachine }
        'HKCU' { [Microsoft.Win32.RegistryHive]::CurrentUser }
        'HKU'  { [Microsoft.Win32.RegistryHive]::Users }
        default { throw "Unsupported registry hive: $HiveName" }
    }
    $view = if ($ViewName -eq 'Registry32') {
        [Microsoft.Win32.RegistryView]::Registry32
    } else {
        [Microsoft.Win32.RegistryView]::Registry64
    }
    try {
        $base = [Microsoft.Win32.RegistryKey]::OpenBaseKey($hive, $view)
        if ([string]::IsNullOrEmpty($SubKey)) {
            return $base
        }
        $sub = $base.OpenSubKey($SubKey, $Writable)
        $base.Dispose()
        return $sub
    } catch {
        return $null
    }
}

function Test-RegistryKeyExists {
    param([string]$HiveName, [string]$SubKey, [string]$ViewName = 'Registry64')
    $key = Open-RegistryViewKey -HiveName $HiveName -SubKey $SubKey -Writable $false -ViewName $ViewName
    if ($null -ne $key) {
        $key.Dispose()
        return $true
    }
    return $false
}

function Get-RegistrySubKeyNames {
    param([string]$HiveName, [string]$SubKey, [string]$ViewName = 'Registry64')
    $key = Open-RegistryViewKey -HiveName $HiveName -SubKey $SubKey -Writable $false -ViewName $ViewName
    if ($null -eq $key) {
        return @()
    }
    try {
        return @($key.GetSubKeyNames())
    } finally {
        $key.Dispose()
    }
}

function Get-RegistryValueData {
    param([string]$HiveName, [string]$SubKey, [string]$ValueName, [string]$ViewName = 'Registry64')
    $key = Open-RegistryViewKey -HiveName $HiveName -SubKey $SubKey -Writable $false -ViewName $ViewName
    if ($null -eq $key) {
        return $null
    }
    try {
        return $key.GetValue($ValueName, $null)
    } finally {
        $key.Dispose()
    }
}

function Get-RegistryValueNames {
    param([string]$HiveName, [string]$SubKey, [string]$ViewName = 'Registry64')
    $key = Open-RegistryViewKey -HiveName $HiveName -SubKey $SubKey -Writable $false -ViewName $ViewName
    if ($null -eq $key) {
        return @()
    }
    try {
        return @($key.GetValueNames())
    } finally {
        $key.Dispose()
    }
}

function Remove-RegistryKeyTree {
    param([string]$HiveName, [string]$SubKey, [string]$ViewName = 'Registry64', [bool]$IsDryRun = $true)
    if (-not (Test-RegistryKeyExists -HiveName $HiveName -SubKey $SubKey -ViewName $ViewName)) {
        return
    }
    $viewNote = if ($ViewName -eq 'Registry32') { ' (32-bit view)' } else { '' }
    $shown = "$HiveName\$SubKey$viewNote"
    $Script:TallyKeys++
    if ($IsDryRun) {
        Write-LogDetail "[dry-run] would delete key $shown"
        return
    }
    $sep = $SubKey.LastIndexOf('\')
    $parentPath = if ($sep -gt 0) { $SubKey.Substring(0, $sep) } else { '' }
    $leaf = if ($sep -ge 0) { $SubKey.Substring($sep + 1) } else { $SubKey }
    $parent = Open-RegistryViewKey -HiveName $HiveName -SubKey $parentPath -Writable $true -ViewName $ViewName
    if ($null -eq $parent) {
        $Script:TallyKeys--
        Write-LogError "Could not open parent to delete $shown"
        return
    }
    try {
        $parent.DeleteSubKeyTree($leaf, $false)
        Write-LogDetail "deleted key $shown"
    } catch {
        $Script:TallyKeys--
        Write-LogError "Could not delete ${shown}: $($_.Exception.Message)"
    } finally {
        $parent.Dispose()
    }
}

function Remove-RegistryValueEntry {
    param([string]$HiveName, [string]$SubKey, [string]$ValueName, [string]$ViewName = 'Registry64', [bool]$IsDryRun = $true)
    $readKey = Open-RegistryViewKey -HiveName $HiveName -SubKey $SubKey -Writable $false -ViewName $ViewName
    if ($null -eq $readKey) {
        return $false
    }
    $exists = $false
    try {
        $exists = $null -ne $readKey.GetValue($ValueName, $null)
    } finally {
        $readKey.Dispose()
    }
    if (-not $exists) {
        return $false
    }
    $shown = "$HiveName\$SubKey [$ValueName]"
    $Script:TallyValues++
    if ($IsDryRun) {
        Write-LogDetail "[dry-run] would delete value $shown"
        return $true
    }
    $writeKey = Open-RegistryViewKey -HiveName $HiveName -SubKey $SubKey -Writable $true -ViewName $ViewName
    if ($null -eq $writeKey) {
        $Script:TallyValues--
        Write-LogError "Could not open key to delete value $shown"
        return $false
    }
    try {
        $writeKey.DeleteValue($ValueName, $false)
        Write-LogDetail "deleted value $shown"
        return $true
    } catch {
        $Script:TallyValues--
        Write-LogError "Could not delete value ${shown}: $($_.Exception.Message)"
        return $false
    } finally {
        $writeKey.Dispose()
    }
}

function Remove-RegistryKeyIfEmpty {
    param([string]$HiveName, [string]$SubKey, [string]$ViewName = 'Registry64', [bool]$IsDryRun = $true)
    if ($IsDryRun) {
        return
    }
    $key = Open-RegistryViewKey -HiveName $HiveName -SubKey $SubKey -Writable $false -ViewName $ViewName
    if ($null -eq $key) {
        return
    }
    $subCount = 0
    $valCount = 0
    try {
        $subCount = $key.SubKeyCount
        $valCount = $key.ValueCount
    } finally {
        $key.Dispose()
    }
    if ($subCount -eq 0 -and $valCount -eq 0) {
        Remove-RegistryKeyTree -HiveName $HiveName -SubKey $SubKey -ViewName $ViewName -IsDryRun $false
    }
}

function Get-InstallerRoots {
    param([AllowEmptyCollection()][string[]]$Sids = @(), [bool]$IncludeAllUsers, [string]$CurrentSid)
    $roots = New-Object System.Collections.Generic.List[hashtable]
    foreach ($sid in $Sids) {
        [void]$roots.Add(@{ Hive = 'HKU'; Base = "$sid\Software\Microsoft\Installer" })
    }
    [void]$roots.Add(@{ Hive = 'HKLM'; Base = 'SOFTWARE\Classes\Installer' })
    foreach ($sid in (Get-RegistrySubKeyNames -HiveName 'HKLM' -SubKey 'SOFTWARE\Microsoft\Windows\CurrentVersion\Installer\Managed')) {
        if ($IncludeAllUsers -or
            $sid.Equals($CurrentSid, [System.StringComparison]::OrdinalIgnoreCase) -or
            $sid.Equals($Script:MachineSid, [System.StringComparison]::OrdinalIgnoreCase)) {
            [void]$roots.Add(@{ Hive = 'HKLM'; Base = "SOFTWARE\Microsoft\Windows\CurrentVersion\Installer\Managed\$sid\Installer" })
        }
    }
    return $roots.ToArray()
}

function Get-UserDataSids {
    param([bool]$IncludeAllUsers, [string]$CurrentSid)
    $sids = New-Object System.Collections.Generic.List[string]
    foreach ($sid in (Get-RegistrySubKeyNames -HiveName 'HKLM' -SubKey 'SOFTWARE\Microsoft\Windows\CurrentVersion\Installer\UserData')) {
        if ($IncludeAllUsers -or
            $sid.Equals($CurrentSid, [System.StringComparison]::OrdinalIgnoreCase) -or
            $sid.Equals($Script:MachineSid, [System.StringComparison]::OrdinalIgnoreCase)) {
            [void]$sids.Add($sid)
        }
    }
    return $sids.ToArray()
}

function Get-ArpRoots {
    param([AllowEmptyCollection()][string[]]$Sids = @())
    $roots = New-Object System.Collections.Generic.List[hashtable]
    foreach ($sid in $Sids) {
        [void]$roots.Add(@{ Hive = 'HKU'; Base = "$sid\Software\Microsoft\Windows\CurrentVersion\Uninstall"; View = 'Registry64' })
    }
    [void]$roots.Add(@{ Hive = 'HKLM'; Base = 'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall'; View = 'Registry64' })
    [void]$roots.Add(@{ Hive = 'HKLM'; Base = 'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall'; View = 'Registry32' })
    return $roots.ToArray()
}

function Add-DiscoveredProduct {
    param(
        [hashtable]$Products,
        [string]$Code,
        [string]$Source,
        [string]$Name = '',
        [string]$Version = ''
    )
    $canon = ConvertTo-CanonicalGuid -Value $Code
    if (-not $canon) {
        return
    }
    if (-not $Products.ContainsKey($canon)) {
        $Products[$canon] = @{
            Code    = $canon
            Packed  = (ConvertTo-PackedGuid -Guid $canon)
            Name    = ''
            Version = ''
            Sources = (New-Object System.Collections.Generic.List[string])
        }
    }
    $entry = $Products[$canon]
    if (-not $entry.Sources.Contains($Source)) {
        [void]$entry.Sources.Add($Source)
    }
    if ([string]::IsNullOrEmpty($entry.Name) -and -not [string]::IsNullOrEmpty($Name)) {
        $entry.Name = $Name
    }
    if ([string]::IsNullOrEmpty($entry.Version) -and -not [string]::IsNullOrEmpty($Version)) {
        $entry.Version = $Version
    }
}

function Find-ProductsViaMsiCom {
    param([hashtable]$Products)
    $installer = $null
    try {
        $installer = New-Object -ComObject WindowsInstaller.Installer
        $installerType = $installer.GetType()
        try {
            $related = $installerType.InvokeMember('RelatedProducts', 'GetProperty', $null, $installer, @($Script:MsiUpgradeCode))
            foreach ($code in $related) {
                Add-DiscoveredProduct -Products $Products -Code ([string]$code) -Source 'Windows Installer COM (UpgradeCode)'
            }
        } catch {
        }
        try {
            $allProducts = $installerType.InvokeMember('Products', 'GetProperty', $null, $installer, $null)
            foreach ($code in $allProducts) {
                $codeStr = [string]$code
                $name = ''
                $publisher = ''
                $ver = ''
                try { $name = [string]$installerType.InvokeMember('ProductInfo', 'GetProperty', $null, $installer, @($codeStr, 'InstalledProductName')) } catch {}
                if ([string]::IsNullOrEmpty($name)) {
                    try { $name = [string]$installerType.InvokeMember('ProductInfo', 'GetProperty', $null, $installer, @($codeStr, 'ProductName')) } catch {}
                }
                try { $publisher = [string]$installerType.InvokeMember('ProductInfo', 'GetProperty', $null, $installer, @($codeStr, 'Publisher')) } catch {}
                if (Test-IsOurProduct -Name $name -Publisher $publisher) {
                    try { $ver = [string]$installerType.InvokeMember('ProductInfo', 'GetProperty', $null, $installer, @($codeStr, 'VersionString')) } catch {}
                    Add-DiscoveredProduct -Products $Products -Code $codeStr -Source 'Windows Installer COM (name + publisher)' -Name $name -Version $ver
                }
            }
        } catch {
        }
    } catch {
        Write-LogDetail "Windows Installer COM discovery unavailable: $($_.Exception.Message)"
    } finally {
        if ($null -ne $installer) {
            try { [void][System.Runtime.InteropServices.Marshal]::FinalReleaseComObject($installer) } catch {}
        }
    }
}

function Find-ProductsViaRegistry {
    param(
        [hashtable]$Products,
        [AllowEmptyCollection()][hashtable[]]$InstallerRoots = @(),
        [AllowEmptyCollection()][string[]]$UserDataSids = @(),
        [AllowEmptyCollection()][hashtable[]]$ArpRoots = @()
    )
    $ucPacked = ConvertTo-PackedGuid -Guid $Script:MsiUpgradeCode
    foreach ($root in $InstallerRoots) {
        $ucPath = "$($root.Base)\UpgradeCodes\$ucPacked"
        foreach ($valName in (Get-RegistryValueNames -HiveName $root.Hive -SubKey $ucPath)) {
            $code = ConvertFrom-PackedGuid -Packed $valName
            if ($code) {
                Add-DiscoveredProduct -Products $Products -Code $code -Source "$($root.Hive)\$ucPath"
            }
        }
        $productsPath = "$($root.Base)\Products"
        foreach ($packed in (Get-RegistrySubKeyNames -HiveName $root.Hive -SubKey $productsPath)) {
            $code = ConvertFrom-PackedGuid -Packed $packed
            if (-not $code) { continue }
            $name = [string](Get-RegistryValueData -HiveName $root.Hive -SubKey "$productsPath\$packed" -ValueName 'ProductName')
            if (-not [string]::IsNullOrEmpty($name) -and $name.StartsWith($Script:ProductNamePrefix, [System.StringComparison]::OrdinalIgnoreCase)) {
                Add-DiscoveredProduct -Products $Products -Code $code -Source "$($root.Hive)\$productsPath" -Name $name
            }
        }
    }

    foreach ($sid in $UserDataSids) {
        $productsPath = "SOFTWARE\Microsoft\Windows\CurrentVersion\Installer\UserData\$sid\Products"
        foreach ($packed in (Get-RegistrySubKeyNames -HiveName 'HKLM' -SubKey $productsPath)) {
            $code = ConvertFrom-PackedGuid -Packed $packed
            if (-not $code) { continue }
            $props = "$productsPath\$packed\InstallProperties"
            $name = [string](Get-RegistryValueData -HiveName 'HKLM' -SubKey $props -ValueName 'DisplayName')
            $pub = [string](Get-RegistryValueData -HiveName 'HKLM' -SubKey $props -ValueName 'Publisher')
            if (Test-IsOurProduct -Name $name -Publisher $pub) {
                $ver = [string](Get-RegistryValueData -HiveName 'HKLM' -SubKey $props -ValueName 'DisplayVersion')
                Add-DiscoveredProduct -Products $Products -Code $code -Source "HKLM\$productsPath" -Name $name -Version $ver
            }
        }
    }

    foreach ($root in $ArpRoots) {
        foreach ($sub in (Get-RegistrySubKeyNames -HiveName $root.Hive -SubKey $root.Base -ViewName $root.View)) {
            $code = ConvertTo-CanonicalGuid -Value $sub
            if (-not $code) { continue }
            $path = "$($root.Base)\$sub"
            $wi = Get-RegistryValueData -HiveName $root.Hive -SubKey $path -ValueName 'WindowsInstaller' -ViewName $root.View
            if ($wi -ne 1) { continue }
            $name = [string](Get-RegistryValueData -HiveName $root.Hive -SubKey $path -ValueName 'DisplayName' -ViewName $root.View)
            $pub = [string](Get-RegistryValueData -HiveName $root.Hive -SubKey $path -ValueName 'Publisher' -ViewName $root.View)
            if (Test-IsOurProduct -Name $name -Publisher $pub) {
                $ver = [string](Get-RegistryValueData -HiveName $root.Hive -SubKey $path -ValueName 'DisplayVersion' -ViewName $root.View)
                Add-DiscoveredProduct -Products $Products -Code $code -Source "$($root.Hive)\$($root.Base)" -Name $name -Version $ver
            }
        }
    }
}

function Find-LegacyBundles {
    param([AllowEmptyCollection()][hashtable[]]$ArpRoots = @())
    $bundles = @{}
    foreach ($root in $ArpRoots) {
        foreach ($sub in (Get-RegistrySubKeyNames -HiveName $root.Hive -SubKey $root.Base -ViewName $root.View)) {
            $path = "$($root.Base)\$sub"
            $codesRaw = Get-RegistryValueData -HiveName $root.Hive -SubKey $path -ValueName 'BundleUpgradeCode' -ViewName $root.View
            if ($null -eq $codesRaw) { continue }
            $codesText = if ($codesRaw -is [string[]]) { $codesRaw -join ' ' } else { [string]$codesRaw }
            if ($codesText.IndexOf($Script:LegacyBundleUpgradeCode, [System.StringComparison]::OrdinalIgnoreCase) -lt 0) {
                continue
            }
            $key = $sub.ToUpperInvariant()
            if (-not $bundles.ContainsKey($key)) {
                $bundles[$key] = @{
                    Id      = $sub
                    Name    = [string](Get-RegistryValueData -HiveName $root.Hive -SubKey $path -ValueName 'DisplayName' -ViewName $root.View)
                    ArpKeys = (New-Object System.Collections.Generic.List[hashtable])
                }
            }
            [void]$bundles[$key].ArpKeys.Add(@{ Hive = $root.Hive; Path = $path; View = $root.View })
        }
    }
    return @($bundles.Values)
}

function Get-CandidateInstallDirs {
    param([AllowEmptyCollection()][string[]]$Sids = @())
    $dirs = New-Object System.Collections.Generic.List[string]
    $addDir = {
        param([string]$Candidate)
        if ([string]::IsNullOrWhiteSpace($Candidate)) { return }
        try {
            $full = [System.IO.Path]::GetFullPath($Candidate).TrimEnd('\')
            foreach ($existing in $dirs) {
                if ($existing.Equals($full, [System.StringComparison]::OrdinalIgnoreCase)) { return }
            }
            [void]$dirs.Add($full)
        } catch {
        }
    }
    $localApp = [Environment]::GetFolderPath('LocalApplicationData')
    if (-not [string]::IsNullOrEmpty($localApp)) {
        & $addDir (Join-Path $localApp 'Programs\7ZLAF Studio')
    }
    foreach ($sid in $Sids) {
        $prefDir = [string](Get-RegistryValueData -HiveName 'HKU' -SubKey "$sid\$($Script:PreferencesSubKey)" -ValueName 'InstallDirectory')
        if (-not [string]::IsNullOrWhiteSpace($prefDir)) {
            & $addDir $prefDir
        }
    }
    return $dirs.ToArray()
}

function Get-ShortcutTarget {
    param([string]$LnkPath)
    $shell = $null
    $shortcut = $null
    try {
        $shell = New-Object -ComObject WScript.Shell
        $shortcut = $shell.CreateShortcut($LnkPath)
        return [string]$shortcut.TargetPath
    } catch {
        return $null
    } finally {
        if ($null -ne $shortcut) {
            try { [void][System.Runtime.InteropServices.Marshal]::FinalReleaseComObject($shortcut) } catch {}
        }
        if ($null -ne $shell) {
            try { [void][System.Runtime.InteropServices.Marshal]::FinalReleaseComObject($shell) } catch {}
        }
    }
}

function Find-LeftoverShortcuts {
    param([AllowEmptyCollection()][string[]]$InstallDirs = @())
    $found = New-Object System.Collections.Generic.List[hashtable]
    $lnkName = "$($Script:ProductNamePrefix).lnk"
    $programsDir = [Environment]::GetFolderPath('Programs')
    $desktopDir = [Environment]::GetFolderPath('Desktop')
    $startMenuFolder = if (-not [string]::IsNullOrEmpty($programsDir)) { Join-Path $programsDir $Script:ProductNamePrefix } else { '' }

    $candidates = @()
    if (-not [string]::IsNullOrEmpty($startMenuFolder)) {
        $candidates += @{ Lnk = (Join-Path $startMenuFolder $lnkName); FolderToPrune = $startMenuFolder }
    }
    if (-not [string]::IsNullOrEmpty($desktopDir)) {
        $candidates += @{ Lnk = (Join-Path $desktopDir $lnkName); FolderToPrune = '' }
    }

    foreach ($cand in $candidates) {
        if (-not (Test-Path -LiteralPath $cand.Lnk -PathType Leaf)) { continue }
        $target = Get-ShortcutTarget -LnkPath $cand.Lnk
        $ours = [string]::IsNullOrWhiteSpace($target) -or (-not (Test-Path -LiteralPath $target))
        if (-not $ours) {
            foreach ($dir in $InstallDirs) {
                if (Test-PathUnder -ChildPath $target -ParentPath $dir) {
                    $ours = $true
                    break
                }
            }
        }
        if ($ours) {
            [void]$found.Add($cand)
        } else {
            Write-LogDetail "keeping shortcut $($cand.Lnk) (target $target still exists)"
        }
    }
    if (-not [string]::IsNullOrEmpty($startMenuFolder) -and (Test-Path -LiteralPath $startMenuFolder -PathType Container)) {
        $alreadyListed = $false
        foreach ($item in $found) {
            if ($item.FolderToPrune -eq $startMenuFolder) { $alreadyListed = $true; break }
        }
        if (-not $alreadyListed) {
            [void]$found.Add(@{ Lnk = ''; FolderToPrune = $startMenuFolder })
        }
    }
    return $found.ToArray()
}

function Find-RunningAppProcesses {
    $found = New-Object System.Collections.Generic.List[System.Diagnostics.Process]
    foreach ($procName in $Script:AppProcessNames) {
        foreach ($proc in @(Get-Process -Name $procName -ErrorAction SilentlyContinue)) {
            if ($proc.Id -ne $PID) {
                [void]$found.Add($proc)
            }
        }
    }
    return $found.ToArray()
}

function Stop-RunningAppsGracefully {
    param([AllowEmptyCollection()][System.Diagnostics.Process[]]$Processes = @(), [bool]$AutoYes, [bool]$IsDryRun)
    if (@($Processes).Count -eq 0) {
        return $null
    }
    if ($IsDryRun) {
        foreach ($p in $Processes) {
            Write-LogDetail "[dry-run] would ask $($p.ProcessName) (PID $($p.Id)) to close gracefully"
        }
        return $null
    }

    $posted = 0
    foreach ($p in $Processes) {
        try {
            if ($p.MainWindowHandle -ne [IntPtr]::Zero) {
                if ($p.CloseMainWindow()) { $posted++ }
            }
        } catch {
        }
    }
    if ($posted -gt 0) {
        Write-LogInfo '  Sent close request to running 7ZLAF Studio window(s); waiting up to 3s...'
        $deadline = [DateTime]::UtcNow.AddSeconds(3)
        while ([DateTime]::UtcNow -lt $deadline) {
            if (@(Find-RunningAppProcesses).Count -eq 0) { break }
            Start-Sleep -Milliseconds 100
        }
    }

    $remaining = @(Find-RunningAppProcesses)
    if ($posted -gt 0 -and @($remaining).Count -eq 0) {
        Write-LogInfo '  Closed running 7ZLAF Studio window(s).'
        return $null
    }

    if (@($remaining).Count -gt 0) {
        $shouldForceStop = $AutoYes
        if (-not $shouldForceStop) {
            if (-not (Test-IsInteractiveConsole)) {
                foreach ($p in $remaining) {
                    Write-LogError "Cannot continue while $($p.ProcessName) (PID $($p.Id)) is running. Close it and re-run."
                }
                return $Script:ExitFailure
            }
            Write-LogWarn 'The following 7ZLAF Studio process(es) are still running:'
            foreach ($p in $remaining) {
                Write-LogWarn "  $($p.ProcessName) (PID $($p.Id))"
            }
            [Console]::Out.Write('Stop the remaining 7ZLAF Studio process(es)? [y/N] ')
            $answer = [Console]::In.ReadLine()
            if ($null -eq $answer -or -not ($answer.Trim().ToLowerInvariant().StartsWith('y'))) {
                Write-LogInfo 'Cancelled; nothing was changed.'
                return $Script:ExitOk
            }
            $shouldForceStop = $true
        }
        if ($shouldForceStop) {
            foreach ($p in $remaining) {
                try {
                    Stop-Process -Id $p.Id -Force -ErrorAction Stop
                    Write-LogInfo "  Stopped $($p.ProcessName) (PID $($p.Id))"
                } catch {
                    Write-LogError "Could not stop $($p.ProcessName) (PID $($p.Id)): $($_.Exception.Message)"
                    return $Script:ExitFailure
                }
            }
        }
    }
    return $null
}

function Format-ProcessArg {
    param([string]$Value)
    if ($null -eq $Value) {
        return '""'
    }
    if ($Value.Length -gt 0 -and $Value -notmatch '[\s"]') {
        return $Value
    }
    $escaped = $Value -replace '(\\*)"', '$1$1\"'
    $escaped = $escaped -replace '(\\+)$', '$1$1'
    return ('"' + $escaped + '"')
}

function Get-MsiUninstallArgumentList {
    param([string]$ProductCode, [string]$LogPath)
    return @(
        '/x',
        $ProductCode,
        '/qn',
        'REBOOT=ReallySuppress',
        'MSIRESTARTMANAGERCONTROL=Disable',
        '/L*v',
        (Format-ProcessArg -Value $LogPath)
    )
}

function Invoke-MsiUninstall {
    param([hashtable]$Product, [bool]$IsDryRun)
    $result = @{ Reboot = $false; SkipScrub = $false }
    $code = $Product.Code
    if ($IsDryRun) {
        Write-LogDetail "[dry-run] would run msiexec.exe /x $code /qn REBOOT=ReallySuppress MSIRESTARTMANAGERCONTROL=Disable"
        return $result
    }
    $tempRoot = if ($env:TEMP) { $env:TEMP } else { [System.IO.Path]::GetTempPath() }
    $msiLog = Join-Path $tempRoot '7zlaf-uninstall-msi.log'
    $argList = @(Get-MsiUninstallArgumentList -ProductCode $code -LogPath $msiLog)
    $argLine = $argList -join ' '
    Write-LogDetail "running msiexec.exe $argLine"
    try {
        $proc = Start-Process -FilePath 'msiexec.exe' -ArgumentList $argLine -Wait -PassThru
        $rc = $proc.ExitCode
    } catch {
        Write-LogWarn "Could not launch msiexec.exe for ${code}: $($_.Exception.Message). Scrubbing leftover registration."
        return $result
    }
    switch ($rc) {
        0 {
            Write-LogInfo "  Uninstalled $code"
        }
        3010 {
            Write-LogInfo "  Uninstalled $code (restart required to finish removing files)"
            $result.Reboot = $true
        }
        1641 {
            Write-LogInfo "  Uninstalled $code (restart required to finish removing files)"
            $result.Reboot = $true
        }
        1605 {
            Write-LogInfo "  $code is not registered with Windows Installer for this account; removing leftover registration"
        }
        1618 {
            Write-LogError 'Another installation is in progress. Let it finish, then run this tool again.'
            $result.SkipScrub = $true
        }
        default {
            Write-LogWarn "Windows Installer returned exit code $rc for $code; scrubbing leftover registration (see $msiLog)."
        }
    }
    return $result
}

function Remove-EmptyDirsBottomUp {
    param([string]$RootDir, [string]$SkipPath = '', [bool]$IsDryRun = $true)
    if (-not (Test-Path -LiteralPath $RootDir -PathType Container)) {
        return
    }
    $dirs = @(Get-ChildItem -LiteralPath $RootDir -Directory -Recurse -ErrorAction SilentlyContinue |
        Sort-Object { $_.FullName.Length } -Descending |
        Select-Object -ExpandProperty FullName)
    $dirs += $RootDir
    foreach ($d in $dirs) {
        if (-not [string]::IsNullOrEmpty($SkipPath) -and (Test-PathUnder -ChildPath $SkipPath -ParentPath $d)) {
            continue
        }
        $items = @(Get-ChildItem -LiteralPath $d -Force -ErrorAction SilentlyContinue)
        if ($items.Count -ne 0) { continue }
        $Script:TallyFiles++
        if ($IsDryRun) {
            Write-LogDetail "[dry-run] would remove empty folder $d"
        } else {
            try {
                Remove-Item -LiteralPath $d -Force -ErrorAction Stop
                Write-LogDetail "removed empty folder $d"
            } catch {
                $Script:TallyFiles--
            }
        }
    }
}

function Clear-InstallDirectory {
    param([string]$DirPath, [bool]$DoPurge, [string]$SelfPath, [bool]$IsDryRun)
    if (-not (Test-Path -LiteralPath $DirPath -PathType Container)) {
        return
    }
    $selfInside = Test-PathUnder -ChildPath $SelfPath -ParentPath $DirPath
    $leaf = Split-Path -Leaf $DirPath
    $safeName = (-not [string]::IsNullOrWhiteSpace($leaf)) -and ($leaf.IndexOf('7ZLAF', [System.StringComparison]::OrdinalIgnoreCase) -ge 0)

    if ($DoPurge -and $safeName) {
        if ($selfInside) {
            foreach ($item in @(Get-ChildItem -LiteralPath $DirPath -Force -ErrorAction SilentlyContinue)) {
                if (Test-PathUnder -ChildPath $SelfPath -ParentPath $item.FullName) { continue }
                $Script:TallyFiles++
                if ($IsDryRun) {
                    Write-LogDetail "[dry-run] would delete $($item.FullName)"
                    continue
                }
                try {
                    Remove-Item -LiteralPath $item.FullName -Recurse -Force -ErrorAction Stop
                    Write-LogDetail "deleted $($item.FullName)"
                } catch {
                    $Script:TallyFiles--
                    Write-LogWarn "Could not delete $($item.FullName): $($_.Exception.Message)"
                }
            }
        } else {
            $Script:TallyFiles++
            if ($IsDryRun) {
                Write-LogDetail "[dry-run] would delete folder $DirPath"
                return
            }
            try {
                Remove-Item -LiteralPath $DirPath -Recurse -Force -ErrorAction Stop
                Write-LogInfo "  Deleted $DirPath"
                return
            } catch {
                $Script:TallyFiles--
                Write-LogWarn "Could not fully delete ${DirPath}: $($_.Exception.Message)"
            }
        }
    } elseif ($DoPurge) {
        Write-LogWarn "Not deleting $DirPath recursively because its name does not contain '7ZLAF'; removing empty folders only."
    }

    $skip = if ($selfInside) { $SelfPath } else { '' }
    Remove-EmptyDirsBottomUp -RootDir $DirPath -SkipPath $skip -IsDryRun $IsDryRun

    if ((Test-Path -LiteralPath $DirPath -PathType Container) -and -not $IsDryRun) {
        $remaining = @(Get-ChildItem -LiteralPath $DirPath -File -Recurse -Force -ErrorAction SilentlyContinue |
            Where-Object { -not $selfInside -or -not $_.FullName.Equals($SelfPath, [System.StringComparison]::OrdinalIgnoreCase) })
        if ($remaining.Count -gt 0) {
            $hint = if ($DoPurge) { '' } else { ' (use -Purge to delete them)' }
            Write-LogInfo "  Kept $($remaining.Count) leftover file(s) in ${DirPath}${hint}"
        }
        if ($selfInside) {
            Write-LogInfo "  Kept $SelfPath (and its folder) because it was started from inside the install directory."
        }
    }
}

# ---- Interactive DOS-style shell menu ---------------------------------------------
# Same visual language as the 7zlaf-cli shell and the Linux uninstaller menu:
# blue panels, double-line borders, menu bar, yellow headings, cyan selection
# bar, grey F-key status bar. Rendered with [Console] colours (no P/Invoke, no
# ANSI/VT requirement) so it works in Windows PowerShell 5.1 conhost and
# Windows Terminal alike. UI layer only: the menu collects the same options
# the command line already accepts (Purge / AllUsers / DryRun) plus an
# explicit confirmation, then the existing discovery/removal flow runs
# unchanged. Cancellation changes nothing.

$Script:DosUseColor = $false
$Script:DosUnicode = $false
$Script:DosWidth = 78
$Script:DosOrigFg = $null
$Script:DosOrigBg = $null
$Script:DosOrigEncoding = $null

function Test-DosMenuAvailable {
    try {
        return (Test-IsInteractiveConsole) -and (-not [Console]::IsOutputRedirected)
    } catch {
        return $false
    }
}

function Initialize-DosStyle {
    $Script:DosUseColor = [string]::IsNullOrEmpty($env:NO_COLOR) -and ($env:TERM -ne 'dumb')
    $Script:DosUnicode = $false
    try {
        $Script:DosOrigEncoding = [Console]::OutputEncoding
        [Console]::OutputEncoding = New-Object System.Text.UTF8Encoding($false)
        $Script:DosUnicode = $true
    } catch {
        $Script:DosOrigEncoding = $null
    }
    try {
        $Script:DosOrigFg = [Console]::ForegroundColor
        $Script:DosOrigBg = [Console]::BackgroundColor
    } catch {
        $Script:DosOrigFg = $null
        $Script:DosOrigBg = $null
    }
    try {
        $w = [Console]::WindowWidth
        if ($w -gt 20 -and $w -lt 80) { $Script:DosWidth = $w - 2 } else { $Script:DosWidth = 78 }
    } catch {
        $Script:DosWidth = 78
    }
    try { [Console]::CursorVisible = $false } catch { }
}

function Restore-DosStyle {
    try {
        if ($null -ne $Script:DosOrigFg) { [Console]::ForegroundColor = $Script:DosOrigFg }
        if ($null -ne $Script:DosOrigBg) { [Console]::BackgroundColor = $Script:DosOrigBg }
    } catch { }
    try { [Console]::CursorVisible = $true } catch { }
    try {
        if ($null -ne $Script:DosOrigEncoding) { [Console]::OutputEncoding = $Script:DosOrigEncoding }
    } catch { }
}

function Get-DosBoxChars {
    if ($Script:DosUnicode) {
        return @{ TL = [string][char]0x2554; TR = [string][char]0x2557; BL = [string][char]0x255A
                  BR = [string][char]0x255D; H = [string][char]0x2550; V = [string][char]0x2551
                  Ptr = [string][char]0x25BA; Bullet = [string][char]0x2022; Check = [string][char]0x221A }
    }
    return @{ TL = '+'; TR = '+'; BL = '+'; BR = '+'; H = '='; V = '|'; Ptr = '>'; Bullet = '*'; Check = 'X' }
}

function Write-DosSegments {
    # Segments: array of @('text', 'ForegroundColor', 'BackgroundColor').
    # The line is padded to the panel width with the last background colour.
    param([object[]]$Segments)
    $total = 0
    foreach ($seg in $Segments) { $total += ([string]$seg[0]).Length }
    foreach ($seg in $Segments) {
        if ($Script:DosUseColor) {
            try {
                [Console]::ForegroundColor = [ConsoleColor]([string]$seg[1])
                [Console]::BackgroundColor = [ConsoleColor]([string]$seg[2])
            } catch { }
        }
        [Console]::Out.Write([string]$seg[0])
    }
    $pad = $Script:DosWidth - $total
    if ($pad -gt 0) { [Console]::Out.Write((' ' * $pad)) }
    [Console]::Out.WriteLine('')
}

function Write-DosMenuBar {
    $left = ' 7ZLAF STUDIO UNINSTALLER   Options   List   Help'
    $right = "v$($Script:ToolVersion) "
    $gap = $Script:DosWidth - $left.Length - $right.Length
    if ($gap -lt 1) { $gap = 1 }
    Write-DosSegments @(
        @($left, 'White', 'DarkBlue'),
        @((' ' * $gap), 'White', 'DarkBlue'),
        @($right, 'Yellow', 'DarkBlue')
    )
}

function Write-DosBorder {
    param([bool]$Top)
    $box = Get-DosBoxChars
    $left = if ($Top) { $box.TL } else { $box.BL }
    $right = if ($Top) { $box.TR } else { $box.BR }
    $line = $left + ($box.H * ($Script:DosWidth - 2)) + $right
    Write-DosSegments @(, @($line, 'White', 'DarkBlue'))
}

function Write-DosPanelLine {
    # One panel content line. Optional foreground colour for the whole text.
    param([string]$Text = '', [string]$Foreground = 'White')
    $box = Get-DosBoxChars
    $inner = $Script:DosWidth - 6
    if ($Text.Length -gt $inner) { $Text = $Text.Substring(0, $inner) }
    Write-DosSegments @(
        @("$($box.V)  ", 'White', 'DarkBlue'),
        @($Text, $Foreground, 'DarkBlue'),
        @((' ' * ($inner - $Text.Length)), 'White', 'DarkBlue'),
        @("  $($box.V)", 'White', 'DarkBlue')
    )
}

function Write-DosTitle {
    param([string]$Title, [string]$Right = '')
    $box = Get-DosBoxChars
    $inner = $Script:DosWidth - 6
    $gap = $inner - $Title.Length - $Right.Length
    if ($gap -lt 1) { $gap = 1 }
    Write-DosSegments @(
        @("$($box.V)  ", 'White', 'DarkBlue'),
        @($Title, 'Yellow', 'DarkBlue'),
        @((' ' * $gap), 'White', 'DarkBlue'),
        @($Right, 'Gray', 'DarkBlue'),
        @("  $($box.V)", 'White', 'DarkBlue')
    )
    Write-DosPanelLine ''
}

function Write-DosFooter {
    param([string]$StatusText)
    Write-DosBorder -Top $false
    Write-DosSegments @(, @(" $StatusText", 'Black', 'Gray'))
}

function Write-DosMenuRow {
    param([bool]$Selected, [string]$Text)
    $box = Get-DosBoxChars
    $inner = $Script:DosWidth - 6
    if ($Text.Length -gt $inner) { $Text = $Text.Substring(0, $inner) }
    if ($Selected) {
        Write-DosSegments @(
            @("$($box.V)", 'White', 'DarkBlue'),
            @(" $($box.Ptr) ", 'Black', 'DarkCyan'),
            @($Text, 'Black', 'DarkCyan'),
            @((' ' * ($inner - $Text.Length)), 'Black', 'DarkCyan'),
            @(' ', 'Black', 'DarkCyan'),
            @("$($box.V)", 'White', 'DarkBlue')
        )
    } else {
        Write-DosSegments @(
            @("$($box.V)   ", 'White', 'DarkBlue'),
            @($Text, 'White', 'DarkBlue'),
            @((' ' * ($inner - $Text.Length)), 'White', 'DarkBlue'),
            @(" $($box.V)", 'White', 'DarkBlue')
        )
    }
}

function Get-DosDiscovery {
    # Read-only discovery for the menu preview, reusing the same finder
    # functions as the main flow. Returns lines plus headline counts.
    param([bool]$IncludeAllUsers, [bool]$IncludePurge)
    $lines = New-Object System.Collections.Generic.List[string]
    $result = @{ Lines = [string[]]@(); Registrations = 0; Shortcuts = 0; Folders = 0 }
    try {
        $currentSid = Get-CurrentUserSid
        if ([string]::IsNullOrEmpty($currentSid)) {
            [void]$lines.Add('Could not determine the current user SID.')
            $result.Lines = $lines.ToArray()
            return $result
        }
        $sids = @(Get-LoadedUserSids -CurrentSid $currentSid -IncludeAllUsers $IncludeAllUsers)
        $instRoots = @(Get-InstallerRoots -Sids $sids -IncludeAllUsers $IncludeAllUsers -CurrentSid $currentSid)
        $udSids = @(Get-UserDataSids -IncludeAllUsers $IncludeAllUsers -CurrentSid $currentSid)
        $arpRoots = @(Get-ArpRoots -Sids $sids)
        $installDirs = @(Get-CandidateInstallDirs -Sids $sids)

        $products = @{}
        Find-ProductsViaMsiCom -Products $products
        Find-ProductsViaRegistry -Products $products -InstallerRoots $instRoots -UserDataSids $udSids -ArpRoots $arpRoots
        $bundles = @(Find-LegacyBundles -ArpRoots $arpRoots)
        $running = @(Find-RunningAppProcesses)
        $shortcuts = @(Find-LeftoverShortcuts -InstallDirs $installDirs)
        $leftoverDirs = @($installDirs | Where-Object { Test-Path -LiteralPath $_ -PathType Container })

        $result.Registrations = $products.Count + $bundles.Count
        $result.Shortcuts = @($shortcuts | Where-Object { -not [string]::IsNullOrEmpty($_.Lnk) }).Count
        $result.Folders = $leftoverDirs.Count

        if ($result.Registrations -eq 0) {
            [void]$lines.Add('No 7ZLAF Studio Windows Installer registrations found.')
        } else {
            [void]$lines.Add("Found $($result.Registrations) 7ZLAF Studio installer registration(s):")
            foreach ($p in $products.Values) {
                $label = if ([string]::IsNullOrEmpty($p.Name)) { '(name unknown)' } else { $p.Name }
                $verNote = if ([string]::IsNullOrEmpty($p.Version)) { '' } else { " ($($p.Version))" }
                [void]$lines.Add("  MSI    $($p.Code)  $label$verNote")
            }
            foreach ($b in $bundles) {
                [void]$lines.Add("  Bundle $($b.Id)  $($b.Name)")
            }
        }
        foreach ($app in $running) {
            [void]$lines.Add("  Running: $($app.ProcessName) (PID $($app.Id)) will be asked to close gracefully")
        }
        foreach ($d in $leftoverDirs) { [void]$lines.Add("  Folder: $d") }
        foreach ($s in $shortcuts) {
            if (-not [string]::IsNullOrEmpty($s.Lnk)) { [void]$lines.Add("  Shortcut: $($s.Lnk)") }
        }
        if ($IncludePurge) {
            foreach ($sid in $sids) {
                if (Test-RegistryKeyExists -HiveName 'HKU' -SubKey "$sid\$($Script:PreferencesSubKey)") {
                    [void]$lines.Add("  Saved preferences: HKCU\$($Script:PreferencesSubKey)")
                    break
                }
            }
        }
    } catch {
        [void]$lines.Add("Discovery failed: $($_.Exception.Message)")
    }
    $result.Lines = $lines.ToArray()
    return $result
}

function Read-DosKey {
    # Returns a token: UP DOWN ENTER ESC SPACE PGUP PGDN F1 F10 or one character.
    $key = [Console]::ReadKey($true)
    switch ($key.Key) {
        'UpArrow'   { return 'UP' }
        'DownArrow' { return 'DOWN' }
        'Enter'     { return 'ENTER' }
        'Escape'    { return 'ESC' }
        'Spacebar'  { return 'SPACE' }
        'PageUp'    { return 'PGUP' }
        'PageDown'  { return 'PGDN' }
        'F1'        { return 'F1' }
        'F10'       { return 'F10' }
        'Tab'       { return 'DOWN' }
        default {
            if ($key.KeyChar -ne [char]0) { return ([string]$key.KeyChar) }
            return ''
        }
    }
}

function Show-DosHelp {
    while ($true) {
        [Console]::Clear()
        Write-DosMenuBar
        Write-DosBorder -Top $true
        Write-DosTitle -Title 'HELP' -Right "v$($Script:ToolVersion)"
        Write-DosPanelLine 'KEYS' 'Yellow'
        Write-DosPanelLine '  Up/Down or j/k   Move the selection'
        Write-DosPanelLine '  Space / Enter    Toggle an option or run the action'
        Write-DosPanelLine '  1 / 2 / 3        Toggle purge / all users / test mode'
        Write-DosPanelLine '  L                View what would be removed'
        Write-DosPanelLine '  U                Uninstall (asks for confirmation first)'
        Write-DosPanelLine '  F1 or ?          This help screen'
        Write-DosPanelLine '  Q / Esc / F10    Cancel and exit, changing nothing'
        Write-DosPanelLine ''
        Write-DosPanelLine 'SAFETY' 'Yellow'
        Write-DosPanelLine '  Your music files are NEVER deleted. Saved settings and'
        Write-DosPanelLine '  leftover install files are kept unless Purge is ticked.'
        Write-DosPanelLine '  Test mode (dry run) previews everything, changes nothing.'
        Write-DosPanelLine '  Administrator rights are requested only after you confirm.'
        Write-DosPanelLine ''
        Write-DosFooter 'F1 Help   F10 Quit   Q/Esc/Enter Back'
        $k = Read-DosKey
        if ($k -in @('q', 'Q', 'ESC', 'ENTER', 'F10')) { return }
    }
}

function Show-DosPreview {
    param([hashtable]$Discovery)
    $lines = @($Discovery.Lines)
    $pageSize = 12
    $offset = 0
    $maxOff = [Math]::Max(0, $lines.Count - $pageSize)
    $box = Get-DosBoxChars
    while ($true) {
        [Console]::Clear()
        Write-DosMenuBar
        Write-DosBorder -Top $true
        Write-DosTitle -Title 'Exact Items Selected for Removal' -Right "$($lines.Count) line(s)"
        if ($lines.Count -eq 0) {
            Write-DosPanelLine 'Nothing was found to remove.' 'Yellow'
        } else {
            $end = [Math]::Min($lines.Count, $offset + $pageSize)
            for ($i = $offset; $i -lt $end; $i++) {
                Write-DosPanelLine " $($box.Bullet) $($lines[$i])"
            }
            Write-DosPanelLine ''
            Write-DosPanelLine "Showing $($offset + 1)-$end of $($lines.Count)" 'Gray'
        }
        Write-DosPanelLine ''
        Write-DosFooter 'Up/Dn Scroll   PgUp/PgDn Page   F1 Help   Q/Esc/Enter Back'
        $k = Read-DosKey
        switch -CaseSensitive ($k) {
            'UP'    { if ($offset -gt 0) { $offset-- } }
            'k'     { if ($offset -gt 0) { $offset-- } }
            'K'     { if ($offset -gt 0) { $offset-- } }
            'DOWN'  { if ($offset -lt $maxOff) { $offset++ } }
            'j'     { if ($offset -lt $maxOff) { $offset++ } }
            'J'     { if ($offset -lt $maxOff) { $offset++ } }
            'PGUP'  { $offset = [Math]::Max(0, $offset - $pageSize) }
            'PGDN'  { $offset = [Math]::Min($maxOff, $offset + $pageSize) }
            'SPACE' { $offset = [Math]::Min($maxOff, $offset + $pageSize) }
            'F1'    { Show-DosHelp }
            '?'     { Show-DosHelp }
            'q'     { return }
            'Q'     { return }
            'ESC'   { return }
            'ENTER' { return }
            'l'     { return }
            'L'     { return }
            'F10'   { return }
        }
    }
}

function Show-DosConfirm {
    # Returns $true if confirmed, $false to go back to the menu.
    param([bool]$DoPurge, [bool]$DoAllUsers, [hashtable]$Discovery)
    $box = Get-DosBoxChars
    while ($true) {
        [Console]::Clear()
        Write-DosMenuBar
        Write-DosBorder -Top $true
        Write-DosTitle -Title 'Confirm Uninstall' -Right ([string]$env:USERNAME)
        Write-DosPanelLine 'Ready to uninstall 7ZLAF Studio:'
        Write-DosPanelLine ''
        Write-DosPanelLine "  $($box.Bullet) Installer registrations : $($Discovery.Registrations)"
        Write-DosPanelLine "  $($box.Bullet) Leftover folders        : $($Discovery.Folders)"
        Write-DosPanelLine "  $($box.Bullet) Shortcuts               : $($Discovery.Shortcuts)"
        if ($DoPurge) {
            Write-DosPanelLine "  $($box.Bullet) Saved settings          : WILL BE DELETED (purge)" 'Red'
        } else {
            Write-DosPanelLine "  $($box.Bullet) Saved settings          : KEPT SAFE" 'Green'
        }
        if ($DoAllUsers) {
            Write-DosPanelLine "  $($box.Bullet) Other users             : registrations cleaned too"
        } else {
            Write-DosPanelLine "  $($box.Bullet) Other users             : left alone"
        }
        Write-DosPanelLine "  $($box.Bullet) Your music files        : SAFE (never touched)" 'Green'
        Write-DosPanelLine ''
        Write-DosPanelLine 'Press Y to confirm and uninstall now.' 'Red'
        Write-DosPanelLine 'Press N or Esc to go back to the menu.'
        Write-DosPanelLine ''
        Write-DosFooter 'Y Yes, Uninstall Now   N/Esc Go Back   F1 Help'
        $k = Read-DosKey
        switch -CaseSensitive ($k) {
            'y'   { return $true }
            'Y'   { return $true }
            'F1'  { Show-DosHelp }
            '?'   { Show-DosHelp }
            'n'   { return $false }
            'N'   { return $false }
            'ESC' { return $false }
            'q'   { return $false }
            'Q'   { return $false }
            'F10' { return $false }
        }
    }
}

function Invoke-DosUninstallMenu {
    # Returns @{ Purge; AllUsers; DryRun } on confirm, $null on cancel.
    param([bool]$InitialPurge, [bool]$InitialAllUsers, [bool]$InitialDryRun)
    $doPurge = $InitialPurge
    $doAllUsers = $InitialAllUsers
    $doDryRun = $InitialDryRun
    $cursor = 4
    $discovery = $null
    $message = ''
    try {
        Initialize-DosStyle
        while ($true) {
            if ($null -eq $discovery) {
                $discovery = Get-DosDiscovery -IncludeAllUsers $doAllUsers -IncludePurge $doPurge
            }
            $box = Get-DosBoxChars
            $check = $box.Check
            $cb1 = if ($doPurge) { "[$check]" } else { '[ ]' }
            $cb2 = if ($doAllUsers) { "[$check]" } else { '[ ]' }
            $cb3 = if ($doDryRun) { "[$check]" } else { '[ ]' }
            $runLabel = if ($doDryRun) { 'RUN TEST (PREVIEW ONLY, CHANGE NOTHING) ->' } else { 'UNINSTALL NOW ->' }
            $rows = @(
                "[1] $cb1 Purge leftover files & saved settings too",
                "[2] $cb2 Clean registrations of all users too",
                "[3] $cb3 Test mode (dry run, change nothing)",
                '[L] View exact list of items to remove',
                "[U] $runLabel",
                '[Q] Cancel and exit (change nothing)'
            )

            [Console]::Clear()
            Write-DosMenuBar
            Write-DosBorder -Top $true
            Write-DosTitle -Title '7ZLAF Studio Uninstaller (Windows)' -Right "v$($Script:ToolVersion)"
            Write-DosPanelLine "Account: $([string]$env:USERNAME)   |   Your music files are NEVER deleted."
            Write-DosPanelLine ''
            Write-DosPanelLine 'WHAT WAS FOUND ON THIS COMPUTER:' 'Yellow'
            Write-DosPanelLine " $($box.Bullet) Installer registrations : $($discovery.Registrations)"
            Write-DosPanelLine " $($box.Bullet) Leftover folders        : $($discovery.Folders)"
            Write-DosPanelLine " $($box.Bullet) Shortcuts               : $($discovery.Shortcuts)"
            Write-DosPanelLine ''
            Write-DosPanelLine 'OPTIONS (press 1-3 or Space to toggle):' 'Yellow'
            for ($i = 0; $i -lt 3; $i++) { Write-DosMenuRow -Selected ($cursor -eq $i) -Text $rows[$i] }
            Write-DosPanelLine ''
            Write-DosPanelLine 'ACTIONS:' 'Yellow'
            for ($i = 3; $i -lt 6; $i++) { Write-DosMenuRow -Selected ($cursor -eq $i) -Text $rows[$i] }
            Write-DosPanelLine ''
            if ($doDryRun) {
                Write-DosPanelLine 'TEST MODE: Will preview only - nothing will be deleted.' 'Yellow'
            } else {
                $purgeWord = if ($doPurge) { 'DELETE' } else { 'KEPT' }
                $usersWord = if ($doAllUsers) { 'ALL USERS' } else { 'THIS USER' }
                Write-DosPanelLine "Summary: Uninstall 7ZLAF Studio  (Settings: $purgeWord | Scope: $usersWord)"
            }
            if (-not [string]::IsNullOrEmpty($message)) {
                Write-DosPanelLine $message 'Yellow'
                $message = ''
            }
            Write-DosFooter 'F1 Help   F10 Quit   Up/Dn Move   Enter Select   1-3 Toggle   Q Quit'

            $k = Read-DosKey
            switch -CaseSensitive ($k) {
                'UP'   { $cursor = ($cursor + 5) % 6 }
                'k'    { $cursor = ($cursor + 5) % 6 }
                'K'    { $cursor = ($cursor + 5) % 6 }
                'DOWN' { $cursor = ($cursor + 1) % 6 }
                'j'    { $cursor = ($cursor + 1) % 6 }
                'J'    { $cursor = ($cursor + 1) % 6 }
                '1'    { $doPurge = -not $doPurge; $discovery = $null; $cursor = 0 }
                '2'    { $doAllUsers = -not $doAllUsers; $discovery = $null; $cursor = 1 }
                '3'    { $doDryRun = -not $doDryRun; $cursor = 2 }
                'l'    { Show-DosPreview -Discovery $discovery }
                'L'    { Show-DosPreview -Discovery $discovery }
                'F1'   { Show-DosHelp }
                '?'    { Show-DosHelp }
                'q'    { return $null }
                'Q'    { return $null }
                'ESC'  { return $null }
                'F10'  { return $null }
                'u'    {
                    if ($doDryRun) {
                        return @{ Purge = $doPurge; AllUsers = $doAllUsers; DryRun = $doDryRun }
                    }
                    if (Show-DosConfirm -DoPurge $doPurge -DoAllUsers $doAllUsers -Discovery $discovery) {
                        return @{ Purge = $doPurge; AllUsers = $doAllUsers; DryRun = $doDryRun }
                    }
                    $message = 'Back in menu - nothing was changed.'
                }
                'U'    {
                    if ($doDryRun) {
                        return @{ Purge = $doPurge; AllUsers = $doAllUsers; DryRun = $doDryRun }
                    }
                    if (Show-DosConfirm -DoPurge $doPurge -DoAllUsers $doAllUsers -Discovery $discovery) {
                        return @{ Purge = $doPurge; AllUsers = $doAllUsers; DryRun = $doDryRun }
                    }
                    $message = 'Back in menu - nothing was changed.'
                }
                'SPACE' {
                    switch ($cursor) {
                        0 { $doPurge = -not $doPurge; $discovery = $null }
                        1 { $doAllUsers = -not $doAllUsers; $discovery = $null }
                        2 { $doDryRun = -not $doDryRun }
                        3 { Show-DosPreview -Discovery $discovery }
                        4 {
                            if ($doDryRun) {
                                return @{ Purge = $doPurge; AllUsers = $doAllUsers; DryRun = $doDryRun }
                            }
                            if (Show-DosConfirm -DoPurge $doPurge -DoAllUsers $doAllUsers -Discovery $discovery) {
                                return @{ Purge = $doPurge; AllUsers = $doAllUsers; DryRun = $doDryRun }
                            }
                            $message = 'Back in menu - nothing was changed.'
                        }
                        5 { return $null }
                    }
                }
                'ENTER' {
                    switch ($cursor) {
                        0 { $doPurge = -not $doPurge; $discovery = $null }
                        1 { $doAllUsers = -not $doAllUsers; $discovery = $null }
                        2 { $doDryRun = -not $doDryRun }
                        3 { Show-DosPreview -Discovery $discovery }
                        4 {
                            if ($doDryRun) {
                                return @{ Purge = $doPurge; AllUsers = $doAllUsers; DryRun = $doDryRun }
                            }
                            if (Show-DosConfirm -DoPurge $doPurge -DoAllUsers $doAllUsers -Discovery $discovery) {
                                return @{ Purge = $doPurge; AllUsers = $doAllUsers; DryRun = $doDryRun }
                            }
                            $message = 'Back in menu - nothing was changed.'
                        }
                        5 { return $null }
                    }
                }
            }
        }
    } finally {
        Restore-DosStyle
        try { [Console]::Clear() } catch { }
    }
}

function Get-SelfElevationArgumentList {
    param(
        [string]$ScriptPath,
        [bool]$DoYes,
        [bool]$DoPurge,
        [bool]$DoAllUsers
    )
    $elevArgs = New-Object System.Collections.Generic.List[string]
    [void]$elevArgs.Add('-NoProfile')
    [void]$elevArgs.Add('-ExecutionPolicy')
    [void]$elevArgs.Add('Bypass')
    [void]$elevArgs.Add('-File')
    [void]$elevArgs.Add((Format-ProcessArg -Value $ScriptPath))
    if ($DoYes) { [void]$elevArgs.Add('-Yes') }
    if ($DoPurge) { [void]$elevArgs.Add('-Purge') }
    if ($DoAllUsers) { [void]$elevArgs.Add('-AllUsers') }
    return $elevArgs.ToArray()
}

function Invoke-SelfElevation {
    param([bool]$DoYes, [bool]$DoPurge, [bool]$DoAllUsers)
    $pwshExe = (Get-Process -Id $PID).Path
    if ([string]::IsNullOrWhiteSpace($pwshExe)) {
        $pwshExe = 'powershell.exe'
    }
    $argList = @(Get-SelfElevationArgumentList -ScriptPath $PSCommandPath -DoYes $DoYes -DoPurge $DoPurge -DoAllUsers $DoAllUsers)
    $argLine = $argList -join ' '

    Write-LogInfo 'Requesting Administrator elevation (UAC)...'
    try {
        $proc = Start-Process -FilePath $pwshExe -ArgumentList $argLine -Verb RunAs -Wait -PassThru
        return $proc.ExitCode
    } catch {
        Write-LogError "Administrator rights are required to uninstall 7ZLAF Studio: $($_.Exception.Message)"
        return $Script:ExitFailure
    }
}

function Invoke-UninstallMain {
    $isDryRun = [bool]$DryRun
    $isYes = [bool]$Yes
    $isPurge = [bool]$Purge
    $isAllUsers = [bool]$AllUsers
    $uiMode = 'auto'
    if ($UI) { $uiMode = '1' }
    if ($NoUI) { $uiMode = '0' }
    $isVersion = [bool]$Version
    $isHelp = [bool]$Help

    foreach ($arg in @($RemainingArgs)) {
        if ([string]::IsNullOrEmpty($arg)) { continue }
        switch -CaseSensitive ($arg) {
            '--dry-run'   { $isDryRun = $true }
            '-y'          { $isYes = $true }
            '--yes'       { $isYes = $true }
            '/quiet'      { $isYes = $true }
            '/q'          { $isYes = $true }
            '--purge'     { $isPurge = $true }
            '--all-users' { $isAllUsers = $true }
            '--ui'        { $uiMode = '1' }
            '--tui'       { $uiMode = '1' }
            '--no-ui'     { $uiMode = '0' }
            '--cli'       { $uiMode = '0' }
            '--version'   { $isVersion = $true }
            '-h'          { $isHelp = $true }
            '--help'      { $isHelp = $true }
            '/?'          { $isHelp = $true }
            default {
                [Console]::Error.WriteLine("Unknown option: $arg")
                [Console]::Error.WriteLine('')
                [Console]::Error.WriteLine((Get-UsageText))
                return $Script:ExitUsage
            }
        }
    }

    if ($isHelp) {
        [Console]::Out.WriteLine((Get-UsageText))
        return $Script:ExitOk
    }
    if ($isVersion) {
        [Console]::Out.WriteLine("7ZLAF-Studio-Uninstall $($Script:ToolVersion)")
        return $Script:ExitOk
    }

    Open-UninstallLog
    try {
        $selfPath = $PSCommandPath
        Write-LogDetail '=================================================================='
        Write-LogDetail "7ZLAF-Studio-Uninstall $($Script:ToolVersion) ($selfPath)"
        Write-LogDetail "arguments: dry-run=$isDryRun, yes=$isYes, purge=$isPurge, all-users=$isAllUsers, ui=$uiMode"
        [Console]::Out.WriteLine("7ZLAF Studio cleanup utility $($Script:ToolVersion)")
        [Console]::Out.WriteLine("Log: $($Script:LogPath)")
        [Console]::Out.WriteLine('')

        # Interactive DOS-style menu: collects Purge/AllUsers/DryRun plus an
        # explicit confirmation, then the existing flow below runs unchanged.
        # -Yes (unattended) and -NoUI never open it; -UI forces it even with
        # -DryRun so test mode can be toggled in the menu.
        $useMenu = ($uiMode -ne '0') -and (-not $isYes) -and
            (($uiMode -eq '1') -or (-not $isDryRun)) -and (Test-DosMenuAvailable)
        if ($useMenu) {
            $menuResult = $null
            $menuFailed = $false
            try {
                $menuResult = Invoke-DosUninstallMenu -InitialPurge $isPurge -InitialAllUsers $isAllUsers -InitialDryRun $isDryRun
            } catch {
                $menuFailed = $true
                Write-LogWarn "Interactive menu unavailable ($($_.Exception.Message)); falling back to plain prompts."
            }
            if (-not $menuFailed) {
                if ($null -eq $menuResult) {
                    Write-LogInfo 'Cancelled; nothing was changed.'
                    return $Script:ExitOk
                }
                $isPurge = [bool]$menuResult.Purge
                $isAllUsers = [bool]$menuResult.AllUsers
                $isDryRun = [bool]$menuResult.DryRun
                # Confirmed in the menu: no second [y/N] prompt, and the
                # elevated child (if any) receives -Yes so it does not
                # reopen the menu.
                $isYes = $true
                Write-LogDetail "menu selection: dry-run=$isDryRun, purge=$isPurge, all-users=$isAllUsers"
                [Console]::Out.WriteLine("7ZLAF Studio cleanup utility $($Script:ToolVersion)")
                [Console]::Out.WriteLine("Log: $($Script:LogPath)")
                [Console]::Out.WriteLine('')
            }
        }

        $elevated = Test-IsElevated
        if (-not $elevated) {
            if ($isDryRun) {
                Write-LogWarn 'Not running as Administrator: dry-run checks current user (HKCU) and readable keys; HKLM and other-user cleanup requires Administrator.'
            } else {
                Close-UninstallLog
                return (Invoke-SelfElevation -DoYes $isYes -DoPurge $isPurge -DoAllUsers $isAllUsers)
            }
        }

        $currentSid = Get-CurrentUserSid
        if ([string]::IsNullOrEmpty($currentSid)) {
            Write-LogError 'Could not determine the current user SID.'
            return $Script:ExitFailure
        }

        $sids = @(Get-LoadedUserSids -CurrentSid $currentSid -IncludeAllUsers $isAllUsers)
        $instRoots = @(Get-InstallerRoots -Sids $sids -IncludeAllUsers $isAllUsers -CurrentSid $currentSid)
        $udSids = @(Get-UserDataSids -IncludeAllUsers $isAllUsers -CurrentSid $currentSid)
        $arpRoots = @(Get-ArpRoots -Sids $sids)
        $installDirs = @(Get-CandidateInstallDirs -Sids $sids)

        # ---- Discover ----
        $products = @{}
        Find-ProductsViaMsiCom -Products $products
        Find-ProductsViaRegistry -Products $products -InstallerRoots $instRoots -UserDataSids $udSids -ArpRoots $arpRoots
        $bundles = @(Find-LegacyBundles -ArpRoots $arpRoots)
        $running = @(Find-RunningAppProcesses)
        $shortcuts = @(Find-LeftoverShortcuts -InstallDirs $installDirs)
        $leftoverDirs = @($installDirs | Where-Object { Test-Path -LiteralPath $_ -PathType Container })

        $ucPacked = ConvertTo-PackedGuid -Guid $Script:MsiUpgradeCode
        $hasUpgradeCodeKey = $false
        foreach ($root in $instRoots) {
            if (Test-RegistryKeyExists -HiveName $root.Hive -SubKey "$($root.Base)\UpgradeCodes\$ucPacked") {
                $hasUpgradeCodeKey = $true
                break
            }
        }
        $hasPrefs = $false
        foreach ($sid in $sids) {
            if (Test-RegistryKeyExists -HiveName 'HKU' -SubKey "$sid\$($Script:PreferencesSubKey)") {
                $hasPrefs = $true
                break
            }
        }

        if ($products.Count -eq 0 -and $bundles.Count -eq 0) {
            Write-LogInfo 'No 7ZLAF Studio Windows Installer registrations found.'
        } else {
            Write-LogInfo "Found $($products.Count + $bundles.Count) 7ZLAF Studio installer registration(s):"
            foreach ($p in $products.Values) {
                $label = if ([string]::IsNullOrEmpty($p.Name)) { '(name unknown)' } else { $p.Name }
                $verNote = if ([string]::IsNullOrEmpty($p.Version)) { '' } else { " ($($p.Version))" }
                Write-LogInfo "  MSI    $($p.Code)  $label$verNote"
                foreach ($src in $p.Sources) { Write-LogDetail "         seen in $src" }
            }
            foreach ($b in $bundles) {
                Write-LogInfo "  Bundle $($b.Id)  $($b.Name)"
            }
        }
        if ($hasUpgradeCodeKey -and $products.Count -eq 0) {
            Write-LogInfo "  Empty UpgradeCode registration $($Script:MsiUpgradeCode)"
        }
        foreach ($app in $running) {
            $verb = if ($isDryRun) { 'would be asked to close gracefully' } else { 'will be asked to close gracefully' }
            Write-LogInfo "  Running: $($app.ProcessName) (PID $($app.Id)) $verb"
        }
        foreach ($d in $leftoverDirs) { Write-LogInfo "  Folder: $d" }
        foreach ($s in $shortcuts) {
            if (-not [string]::IsNullOrEmpty($s.Lnk)) { Write-LogInfo "  Shortcut: $($s.Lnk)" }
        }
        if ($isPurge -and $hasPrefs) {
            Write-LogInfo "  Saved preferences: HKCU\$($Script:PreferencesSubKey)"
        }

        $anyShortcutFile = @($shortcuts | Where-Object { -not [string]::IsNullOrEmpty($_.Lnk) }).Count -gt 0
        if ($products.Count -eq 0 -and $bundles.Count -eq 0 -and -not $hasUpgradeCodeKey -and
            $leftoverDirs.Count -eq 0 -and -not $anyShortcutFile -and -not ($isPurge -and $hasPrefs)) {
            [Console]::Out.WriteLine('')
            Write-LogInfo 'Nothing to clean up. A fresh install or downgrade of 7ZLAF Studio should succeed.'
            return $Script:ExitOk
        }

        if (-not $isDryRun -and -not $isYes) {
            if (-not (Test-IsInteractiveConsole)) {
                Write-LogError 'No interactive console to confirm on. Re-run with -Yes for unattended use.'
                return $Script:ExitUsage
            }
            [Console]::Out.WriteLine('')
            [Console]::Out.Write('Uninstall 7ZLAF Studio and remove the registrations listed above? [y/N] ')
            $reply = [Console]::In.ReadLine()
            if ($null -eq $reply -or -not ($reply.Trim().ToLowerInvariant().StartsWith('y'))) {
                Write-LogInfo 'Cancelled; nothing was changed.'
                return $Script:ExitOk
            }
        }
        [Console]::Out.WriteLine('')

        # ---- Remove ----
        $stopResult = Stop-RunningAppsGracefully -Processes $running -AutoYes $isYes -IsDryRun $isDryRun
        if ($null -ne $stopResult) {
            return $stopResult
        }

        $reboot = $false
        $toScrub = @()
        if ($products.Count -gt 0) {
            Write-LogInfo $(if ($isDryRun) { 'Windows Installer products (dry run):' } else { 'Uninstalling Windows Installer products...' })
            foreach ($p in $products.Values) {
                $res = Invoke-MsiUninstall -Product $p -IsDryRun $isDryRun
                if ($res.Reboot) { $reboot = $true }
                if (-not $res.SkipScrub) { $toScrub += $p }
            }
        }

        $beforeKeys = $Script:TallyKeys
        $beforeVals = $Script:TallyValues

        # Scrub orphaned Installer / Uninstall registry keys (msiexec handles cached MSI files itself).
        foreach ($p in $toScrub) {
            foreach ($root in $instRoots) {
                Remove-RegistryKeyTree -HiveName $root.Hive -SubKey "$($root.Base)\Products\$($p.Packed)" -IsDryRun $isDryRun
                Remove-RegistryKeyTree -HiveName $root.Hive -SubKey "$($root.Base)\Features\$($p.Packed)" -IsDryRun $isDryRun
                $ucBase = "$($root.Base)\UpgradeCodes"
                foreach ($uc in (Get-RegistrySubKeyNames -HiveName $root.Hive -SubKey $ucBase)) {
                    $ucKey = "$ucBase\$uc"
                    if (Remove-RegistryValueEntry -HiveName $root.Hive -SubKey $ucKey -ValueName $p.Packed -IsDryRun $isDryRun) {
                        Remove-RegistryKeyIfEmpty -HiveName $root.Hive -SubKey $ucKey -IsDryRun $isDryRun
                    }
                }
            }
            foreach ($sid in $udSids) {
                Remove-RegistryKeyTree -HiveName 'HKLM' -SubKey "SOFTWARE\Microsoft\Windows\CurrentVersion\Installer\UserData\$sid\Products\$($p.Packed)" -IsDryRun $isDryRun
            }
            foreach ($root in $arpRoots) {
                Remove-RegistryKeyTree -HiveName $root.Hive -SubKey "$($root.Base)\$($p.Code)" -ViewName $root.View -IsDryRun $isDryRun
            }
            foreach ($sid in $sids) {
                Remove-RegistryKeyTree -HiveName 'HKU' -SubKey "$sid\Software\Classes\Installer\Dependencies\$($p.Code)" -IsDryRun $isDryRun
            }
            Remove-RegistryKeyTree -HiveName 'HKLM' -SubKey "SOFTWARE\Classes\Installer\Dependencies\$($p.Code)" -IsDryRun $isDryRun
        }

        if ($toScrub.Count -gt 0) {
            foreach ($sid in $udSids) {
                $compBase = "SOFTWARE\Microsoft\Windows\CurrentVersion\Installer\UserData\$sid\Components"
                foreach ($comp in (Get-RegistrySubKeyNames -HiveName 'HKLM' -SubKey $compBase)) {
                    $compKey = "$compBase\$comp"
                    $removedAny = $false
                    foreach ($p in $toScrub) {
                        if (Remove-RegistryValueEntry -HiveName 'HKLM' -SubKey $compKey -ValueName $p.Packed -IsDryRun $isDryRun) {
                            $removedAny = $true
                        }
                    }
                    if ($removedAny) {
                        Remove-RegistryKeyIfEmpty -HiveName 'HKLM' -SubKey $compKey -IsDryRun $isDryRun
                    }
                }
            }
        }

        foreach ($b in $bundles) {
            foreach ($k in $b.ArpKeys) {
                Remove-RegistryKeyTree -HiveName $k.Hive -SubKey $k.Path -ViewName $k.View -IsDryRun $isDryRun
            }
            foreach ($sid in $sids) {
                Remove-RegistryKeyTree -HiveName 'HKU' -SubKey "$sid\Software\Classes\Installer\Dependencies\$($b.Id)" -IsDryRun $isDryRun
            }
            Remove-RegistryKeyTree -HiveName 'HKLM' -SubKey "SOFTWARE\Classes\Installer\Dependencies\$($b.Id)" -IsDryRun $isDryRun
        }

        if ($Script:ErrorCount -eq 0) {
            foreach ($root in $instRoots) {
                Remove-RegistryKeyTree -HiveName $root.Hive -SubKey "$($root.Base)\UpgradeCodes\$ucPacked" -IsDryRun $isDryRun
            }
        }

        if ($isPurge) {
            foreach ($sid in $sids) {
                Remove-RegistryKeyTree -HiveName 'HKU' -SubKey "$sid\$($Script:PreferencesSubKey)" -IsDryRun $isDryRun
                Remove-RegistryKeyIfEmpty -HiveName 'HKU' -SubKey "$sid\$($Script:PreferencesParentSubKey)" -IsDryRun $isDryRun
            }
        }

        $dKeys = $Script:TallyKeys - $beforeKeys
        $dVals = $Script:TallyValues - $beforeVals
        $verbReg = if ($isDryRun) { 'Would remove' } else { 'Removed' }
        Write-LogInfo "$verbReg $dKeys registry key(s) and $dVals value(s)."

        $beforeFiles = $Script:TallyFiles
        foreach ($s in $shortcuts) {
            if (-not [string]::IsNullOrEmpty($s.Lnk) -and (Test-Path -LiteralPath $s.Lnk -PathType Leaf)) {
                $Script:TallyFiles++
                if ($isDryRun) {
                    Write-LogDetail "[dry-run] would delete shortcut $($s.Lnk)"
                } else {
                    try {
                        Remove-Item -LiteralPath $s.Lnk -Force -ErrorAction Stop
                        Write-LogDetail "deleted shortcut $($s.Lnk)"
                    } catch {
                        $Script:TallyFiles--
                        Write-LogWarn "Could not delete shortcut $($s.Lnk): $($_.Exception.Message)"
                    }
                }
            }
            if (-not [string]::IsNullOrEmpty($s.FolderToPrune)) {
                Remove-EmptyDirsBottomUp -RootDir $s.FolderToPrune -IsDryRun $isDryRun
            }
        }
        foreach ($d in $installDirs) {
            Clear-InstallDirectory -DirPath $d -DoPurge $isPurge -SelfPath $selfPath -IsDryRun $isDryRun
        }
        $dFiles = $Script:TallyFiles - $beforeFiles
        if ($dFiles -gt 0) {
            $verbFiles = if ($isDryRun) { 'Would remove' } else { 'Removed' }
            Write-LogInfo "$verbFiles $dFiles leftover file/folder item(s)."
        }

        [Console]::Out.WriteLine('')
        if ($Script:ErrorCount -gt 0) {
            Write-LogError "Cleanup finished with $($Script:ErrorCount) error(s). See $($Script:LogPath)"
            return $Script:ExitFailure
        }
        if ($isDryRun) {
            Write-LogInfo "Dry run complete; nothing was changed. Details: $($Script:LogPath)"
            return $Script:ExitOk
        }
        if ($reboot) {
            Write-LogInfo '7ZLAF Studio was removed. Restart Windows to finish, then install the MSI you want.'
            return $Script:ExitRebootRequired
        }
        Write-LogInfo '7ZLAF Studio was removed. You can now install any 7ZLAF Studio MSI, including an older version.'
        return $Script:ExitOk
    } finally {
        Close-UninstallLog
    }
}

if ($MyInvocation.InvocationName -ne '.') {
    $code = Invoke-UninstallMain
    exit $code
}
