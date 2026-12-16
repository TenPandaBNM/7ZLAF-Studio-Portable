param([string]$MsiPath = (Join-Path $PSScriptRoot 'dist\7ZLAF-Studio-0.0.6.1-beta5-x64.msi'))
$ErrorActionPreference = 'Stop'
$installer = New-Object -ComObject WindowsInstaller.Installer
$msi = [System.IO.Path]::GetFullPath($MsiPath)
$db = $installer.GetType().InvokeMember('OpenDatabase', 'InvokeMethod', $null, $installer, @($msi, 0))

function Rows([string]$sql, [int]$columns) {
	$view = $db.OpenView($sql)
	$view.Execute() | Out-Null
	while ($record = $view.Fetch()) {
		$row = @(for ($index = 1; $index -le $columns; $index++) {
			$record.GetType().InvokeMember('StringData', 'GetProperty', $null, $record, @($index))
		})
		,$row
	}
	$view.Close() | Out-Null
}
function Check([bool]$condition, [string]$message) {
	if (-not $condition) { throw $message }
}
function Property($session, [string]$name) {
	$session.GetType().InvokeMember('Property', 'GetProperty', $null, $session, @($name))
}
function Set-SessionProperty($session, [string]$name, [string]$value) {
	$session.GetType().InvokeMember('Property', 'SetProperty', $null, $session, @($name, $value)) | Out-Null
}
function Action($session, [string]$action) {
	$result = $session.GetType().InvokeMember('DoAction', 'InvokeMethod', $null, $session, @($action))
	Check ($result -eq 1) "Action $action failed: $result"
}
function RunConditionalSetActions($session, $actionPairs) {
	foreach ($pair in $actionPairs) {
		$condition = $session.GetType().InvokeMember('EvaluateCondition', 'InvokeMethod', $null, $session, @($pair[1]))
		if ($condition -eq 1) { Action $session $pair[0] }
	}
}
function Simulate($savedInstall, $savedOutput, $requestedInstall, $requestedOutput, $systemMusic, $expectedInstall, $expectedOutput) {
	$session = $installer.GetType().InvokeMember('OpenPackage', 'InvokeMethod', $null, $installer, @($msi, 1))
	foreach ($pair in @(
		@('SAVEDINSTALLFOLDER', $savedInstall),
		@('SAVEDOUTPUTFOLDER', $savedOutput),
		@('SYSTEMMUSICFOLDER', $systemMusic),
		@('INSTALLFOLDER', $requestedInstall),
		@('OUTPUTFOLDER', $requestedOutput)
	)) {
		if ($pair[1]) { Set-SessionProperty $session $pair[0] $pair[1] }
	}
	RunConditionalSetActions $session @(
		@('SetINSTALLFOLDER', 'NOT INSTALLFOLDER AND SAVEDINSTALLFOLDER'),
		@('SetOUTPUTFOLDER', 'NOT OUTPUTFOLDER AND SAVEDOUTPUTFOLDER'),
		@('SetSystemMusicFolder', 'NOT OUTPUTFOLDER AND NOT SAVEDOUTPUTFOLDER AND SYSTEMMUSICFOLDER'),
		@('SetDefaultOutputFolder', 'NOT OUTPUTFOLDER AND NOT SAVEDOUTPUTFOLDER AND NOT SYSTEMMUSICFOLDER')
	)
	foreach ($action in @('CostInitialize', 'FileCost', 'CostFinalize')) { Action $session $action }
	Check ((Property $session 'INSTALLFOLDER').TrimEnd('\') -eq $expectedInstall.TrimEnd('\')) 'Incorrect install directory resolution'
	Check ((Property $session 'OUTPUTFOLDER').TrimEnd('\') -eq $expectedOutput.TrimEnd('\')) 'Incorrect output directory resolution'
	[System.Runtime.InteropServices.Marshal]::FinalReleaseComObject($session) | Out-Null
}

function SimulateOptions([hashtable]$presetProps, [hashtable]$expectedProps) {
	$session = $installer.GetType().InvokeMember('OpenPackage', 'InvokeMethod', $null, $installer, @($msi, 1))
	foreach ($k in $presetProps.Keys) {
		Set-SessionProperty $session $k $presetProps[$k]
	}
	RunConditionalSetActions $session @(
		@('RestoreStartMenuShortcut', 'NOT STARTMENUSHORTCUT AND SAVEDSTARTMENUSHORTCUT'),
		@('DefaultStartMenuShortcut', 'NOT STARTMENUSHORTCUT AND NOT SAVEDSTARTMENUSHORTCUT'),
		@('ClearStartMenuShortcutZero', 'STARTMENUSHORTCUT = "0"'),
		@('RestoreDesktopShortcut', 'NOT DESKTOPSHORTCUT AND SAVEDDESKTOPSHORTCUT'),
		@('DefaultDesktopShortcut', 'NOT DESKTOPSHORTCUT AND NOT SAVEDDESKTOPSHORTCUT'),
		@('ClearDesktopShortcutZero', 'DESKTOPSHORTCUT = "0"'),
		@('RestoreAssociate7zlaf', 'NOT ASSOCIATE7ZLAF AND SAVEDASSOCIATE7ZLAF'),
		@('DefaultAssociate7zlaf', 'NOT ASSOCIATE7ZLAF AND NOT SAVEDASSOCIATE7ZLAF'),
		@('ClearAssociate7zlafZero', 'ASSOCIATE7ZLAF = "0"'),
		@('RestoreExplorerContextMenu', 'NOT EXPLORERCONTEXTMENU AND SAVEDEXPLORERCONTEXTMENU'),
		@('DefaultExplorerContextMenu', 'NOT EXPLORERCONTEXTMENU AND NOT SAVEDEXPLORERCONTEXTMENU'),
		@('ClearExplorerContextMenuZero', 'EXPLORERCONTEXTMENU = "0"'),
		@('RestoreInstallCli', 'NOT INSTALLCLI AND SAVEDINSTALLCLI'),
		@('DefaultInstallCli', 'NOT INSTALLCLI AND NOT SAVEDINSTALLCLI'),
		@('ClearInstallCliZero', 'INSTALLCLI = "0"'),
		@('RestoreAddCliPath', 'NOT ADDCLIPATH AND SAVEDADDCLIPATH'),
		@('ClearAddCliPathZero', 'ADDCLIPATH = "0"'),
		@('RestoreDefaultColorTheme', 'NOT DEFAULTCOLORTHEME AND SAVEDDEFAULTCOLORTHEME'),
		@('SetDefaultColorTheme', 'NOT DEFAULTCOLORTHEME'),
		@('RestoreDefaultEncoderMode', 'NOT DEFAULTENCODERMODE AND SAVEDDEFAULTENCODERMODE'),
		@('SetDefaultEncoderMode', 'NOT DEFAULTENCODERMODE'),
		@('RestoreDefaultCdAutoLoad', 'NOT DEFAULTCDAUTOLOAD AND SAVEDDEFAULTCDAUTOLOAD'),
		@('DefaultCdAutoLoadOn', 'NOT DEFAULTCDAUTOLOAD AND NOT SAVEDDEFAULTCDAUTOLOAD'),
		@('ClearDefaultCdAutoLoadZero', 'DEFAULTCDAUTOLOAD = "0"'),
		@('RestoreDefaultOnlineArt', 'NOT DEFAULTONLINEART AND SAVEDDEFAULTONLINEART'),
		@('DefaultOnlineArtOn', 'NOT DEFAULTONLINEART AND NOT SAVEDDEFAULTONLINEART'),
		@('ClearDefaultOnlineArtZero', 'DEFAULTONLINEART = "0"')
	)
	foreach ($ek in $expectedProps.Keys) {
		$actual = Property $session $ek
		Check ($actual -eq $expectedProps[$ek]) "Property $ek expected '$($expectedProps[$ek])', got '$actual'"
	}
	[System.Runtime.InteropServices.Marshal]::FinalReleaseComObject($session) | Out-Null
}

$properties = @{}
Rows 'SELECT `Property`, `Value` FROM `Property`' 2 | ForEach-Object { $properties[$_[0]] = $_[1] }
Check ($properties['ProductName'] -eq '7ZLAF Studio 0.0.6.1-beta5') 'Incorrect installer product name'
Check ($properties['ProductVersion'] -eq '0.6.13') 'Incorrect numeric MSI product version'
Check ($properties['UpgradeCode'] -eq '{6C9F0F19-76AF-4B10-8AE5-14654E2CB56C}') 'Incorrect MSI UpgradeCode'
Check ($properties['WIXUI_EXITDIALOGOPTIONALCHECKBOXTEXT'] -eq 'Launch 7ZLAF Studio') 'Missing ExitDialog Launch checkbox text'
foreach ($secureProp in @(
	'INSTALLFOLDER', 'OUTPUTFOLDER', 'STARTMENUSHORTCUT', 'DESKTOPSHORTCUT',
	'ASSOCIATE7ZLAF', 'EXPLORERCONTEXTMENU', 'INSTALLCLI', 'ADDCLIPATH',
	'DEFAULTCOLORTHEME', 'DEFAULTENCODERMODE', 'DEFAULTCDAUTOLOAD', 'DEFAULTONLINEART'
)) {
	Check (($properties['SecureCustomProperties'] -split ';') -contains $secureProp) "Property $secureProp missing from SecureCustomProperties"
}

$events = @(Rows 'SELECT `Dialog_`, `Control_`, `Event`, `Argument` FROM `ControlEvent`' 4 | ForEach-Object { $_ -join '|' })
Check ($events -contains 'InstallDirDlg|Next|NewDialog|OutputDirDlg') 'Missing OutputDirDlg forward navigation'
Check ($events -contains 'OutputDirDlg|Next|NewDialog|InstallOptionsDlg') 'Missing InstallOptionsDlg forward navigation'
Check ($events -contains 'InstallOptionsDlg|Back|NewDialog|OutputDirDlg') 'Missing InstallOptionsDlg back navigation'
Check ($events -contains 'InstallOptionsDlg|Next|NewDialog|StudioDefaultsDlg') 'Missing StudioDefaultsDlg forward navigation'
Check ($events -contains 'StudioDefaultsDlg|Back|NewDialog|InstallOptionsDlg') 'Missing StudioDefaultsDlg back navigation'
Check ($events -contains 'StudioDefaultsDlg|Next|NewDialog|VerifyReadyDlg') 'Missing StudioDefaultsDlg confirmation navigation'
Check ($events -contains 'VerifyReadyDlg|Back|NewDialog|StudioDefaultsDlg') 'Missing VerifyReadyDlg back navigation to StudioDefaultsDlg'
Check ($events -contains 'ExitDialog|Finish|DoAction|LaunchApplication') 'Missing ExitDialog LaunchApplication custom action trigger'

$controls = @(Rows 'SELECT `Dialog_`, `Control`, `Type` FROM `Control`' 3 | ForEach-Object { $_ -join '|' })
Check ($controls -contains 'OutputDirDlg|BottomLine|Line') 'Missing BottomLine separator on OutputDirDlg'

$controlConditions = @(Rows 'SELECT `Dialog_`, `Control_`, `Action`, `Condition` FROM `ControlCondition`' 4 | ForEach-Object { $_ -join '|' })
Check ($controlConditions -contains 'InstallOptionsDlg|AddCliPathCheck|disable|INSTALLCLI <> "1"') 'Missing disable condition on AddCliPathCheck when INSTALLCLI <> "1"'
Check ($controlConditions -contains 'InstallOptionsDlg|AddCliPathCheck|enable|INSTALLCLI = "1"') 'Missing enable condition on AddCliPathCheck when INSTALLCLI = "1"'

$combos = @(Rows 'SELECT `Property`, `Value` FROM `ComboBox`' 2 | ForEach-Object { $_ -join '|' })
foreach ($comboEntry in @(
	'DEFAULTCOLORTHEME|system', 'DEFAULTCOLORTHEME|dark', 'DEFAULTCOLORTHEME|light',
	'DEFAULTENCODERMODE|v6_standard', 'DEFAULTENCODERMODE|v6_potato',
	'DEFAULTENCODERMODE|v6_high', 'DEFAULTENCODERMODE|v6_experimental', 'DEFAULTENCODERMODE|classic'
)) {
	Check ($combos -contains $comboEntry) "Missing ComboBox item: $comboEntry"
}

$directories = @(Rows 'SELECT `Directory` FROM `Directory`' 1 | ForEach-Object { $_[0] })
Check ($directories -contains 'INSTALLFOLDER') 'Missing INSTALLFOLDER directory'
Check ($directories -contains 'DesktopFolder') 'Missing DesktopFolder directory'
Check ($directories -contains 'OUTPUTBROWSEDIR') 'Missing safe OUTPUTBROWSEDIR browse directory'
Check ($directories -notcontains 'OUTPUTFOLDER') 'OUTPUTFOLDER must not be in Directory table (prevents Error 1327 on unplugged external drives)'
Check ($directories -notcontains 'PREVIEWFOLDER') 'Unexpected legacy PREVIEWFOLDER directory'

$launchConditions = @(Rows 'SELECT `Condition` FROM `LaunchCondition`' 1 | ForEach-Object { $_[0] })
Check ([bool]($launchConditions -match 'VCREDIST_X64_OK')) 'Missing VC++ 14.44+ Redistributable LaunchCondition'

# Verify MajorUpgrade table & RemoveExistingProducts action so upgrading from older Qt 6 MSIs removes all legacy Qt6*.dll / platforms\ components cleanly
$upgradeRows = @(Rows 'SELECT `UpgradeCode`, `VersionMin`, `VersionMax`, `Attributes` FROM `Upgrade`' 4)
Check ($upgradeRows.Count -ge 1) 'Missing Upgrade table rows for MajorUpgrade cleanup of prior Qt6 MSI components'
Check ([bool]($upgradeRows | Where-Object { $_[0] -eq '{6C9F0F19-76AF-4B10-8AE5-14654E2CB56C}' -and $_[2] -eq '0.6.13' })) 'Missing MajorUpgrade rule targeting prior < 0.6.13 installations'
$execActions = @(Rows 'SELECT `Action` FROM `InstallExecuteSequence`' 1 | ForEach-Object { $_[0] })
Check ($execActions -contains 'FindRelatedProducts') 'Missing FindRelatedProducts in InstallExecuteSequence'
Check ($execActions -contains 'RemoveExistingProducts') 'Missing RemoveExistingProducts in InstallExecuteSequence (required to purge old Qt6*.dll on upgrade)'

$features = @(Rows 'SELECT `Feature` FROM `Feature`' 1 | ForEach-Object { $_[0] })
Check ($features -contains 'MainFeature') 'Missing MainFeature'
Check ($features -notcontains 'PreviewFeature') 'Unexpected legacy PreviewFeature'

$components = @{}
Rows 'SELECT `Component`, `Condition` FROM `Component`' 2 | ForEach-Object { $components[$_[0]] = $_[1] }
Check ($components['StartMenuShortcut'] -eq 'STARTMENUSHORTCUT = "1"') 'StartMenuShortcut condition mismatch'
Check ($components['DesktopShortcutComponent'] -eq 'DESKTOPSHORTCUT = "1"') 'DesktopShortcutComponent condition mismatch'
Check ($components['FileAssociation7zlaf'] -eq 'ASSOCIATE7ZLAF = "1"') 'FileAssociation7zlaf condition mismatch'
Check ($components['ExplorerFolderContextMenu'] -eq 'EXPLORERCONTEXTMENU = "1"') 'ExplorerFolderContextMenu condition mismatch'
Check ($components['CliToolComponent'] -eq 'INSTALLCLI = "1"') 'CliToolComponent condition mismatch'
Check ($components['CliPathEnvironmentComponent'] -eq 'INSTALLCLI = "1" AND ADDCLIPATH = "1"') 'CliPathEnvironmentComponent condition mismatch'

$shortcuts = @(Rows 'SELECT `Shortcut`, `Directory_`, `Target` FROM `Shortcut`' 3 | ForEach-Object { $_ -join '|' })
Check ($shortcuts -contains 'AppStartMenuShortcut|AppProgramMenuFolder|[INSTALLFOLDER]7ZLAF-Studio.exe') 'Missing Start Menu shortcut row'
Check ($shortcuts -contains 'AppDesktopShortcut|DesktopFolder|[INSTALLFOLDER]7ZLAF-Studio.exe') 'Missing Desktop shortcut row'
Check ([bool](-not ($shortcuts -match '\[PREVIEWFOLDER\]'))) 'Unexpected legacy PREVIEWFOLDER shortcut'

$envRows = @(Rows 'SELECT `Name`, `Value`, `Component_` FROM `Environment`' 3 | ForEach-Object { $_ -join '|' })
Check ($envRows -contains '=-PATH|[~];[INSTALLFOLDER]|CliPathEnvironmentComponent') "Unexpected user PATH Environment row: $($envRows -join ', ')"

$files = @(Rows 'SELECT `FileName` FROM `File`' 1 | ForEach-Object { $_[0] })
$appExes = @($files | Where-Object { $_ -match '(^|\|)7ZLAF-Studio\.exe$' })
Check ($appExes.Count -eq 1) "Expected single 7ZLAF-Studio.exe in MSI, found $($appExes.Count)"
$cliExes = @($files | Where-Object { $_ -match '(^|\|)7zlaf-cli\.exe$' })
Check ($cliExes.Count -eq 1) "Expected single 7zlaf-cli.exe in MSI (no duplicate from AppFiles), found $($cliExes.Count)"
Check ([bool](-not ($files -match '(^|\|)7ZLAF Qt Preview\.exe$'))) 'Unexpected legacy 7ZLAF Qt Preview.exe in Windows installer'
Check ([bool](-not ($files -match '(^|\|)(_tkinter\.pyd|tcl86t\.dll|tk86t\.dll|python3.*\.dll|Qt6VirtualKeyboard\.dll|dxcompiler\.dll|dxil\.dll)$'))) 'Unexpected Python, Tcl/Tk, GPL QtVirtualKeyboard, or DirectX shader compiler runtime bundled in native C++23 MSI'
Check ([bool](-not ($files -match '(^|\|)qoffscreen\.dll$'))) 'Unexpected platforms\qoffscreen.dll in MSI payload (CI-only plugin)'
foreach ($name in @(
	'7zlaf_core.dll', '7zlaf-cli.exe',
	'full-changelog.html', 'default-album-art.png',
	'LICENSE.txt', 'NOTICE.txt',
	'liblzma-COPYING.0BSD.txt', 'lfreist-hwinfo-MIT.txt', 'PCI-IDS-LICENSE.txt', 'pci.ids-source.txt'
)) {
	Check ([bool]($files -match ('(^|\|)' + [regex]::Escape($name) + '$'))) "Missing required native runtime or attribution file: $name"
}
$hasQtPayload = [bool]($files -match '(^|\|)Qt6Widgets\.dll$')
$hasSlintPayload = [bool]($files -match '(^|\|)[Ss]lint.*\.dll$') -or [bool]($files -match '(^|\|)Slint-Royalty-Free-2\.0\.txt$')
if ($hasQtPayload) {
	Check ([bool]($files -match '(^|\|)qwindows\.dll$')) 'Missing required Qt Windows platform plugin platforms\qwindows.dll in Qt MSI payload'
	foreach ($qtLic in @('LGPL-3.0.txt', 'GPL-3.0.txt', 'Qt6-LGPL-NOTICE.txt')) {
		Check ([bool]($files -match ('(^|\|)' + [regex]::Escape($qtLic) + '$'))) "Missing Qt license file: $qtLic"
	}
	$requiredSpdx = @('qtbase-', 'qtimageformats-', 'qtsvg-')
	if (($directories -contains 'translations') -or [bool]($files -match '\.qm$')) {
		$requiredSpdx += 'qttranslations-'
	}
	foreach ($spdxPrefix in $requiredSpdx) {
		$spdxMatches = @($files | Where-Object { $_ -match ('(^|\|)' + [regex]::Escape($spdxPrefix) + '[^|]+\.spdx$') })
		Check ($spdxMatches.Count -eq 1) "Expected single Qt 6 SPDX attribution manifest for $spdxPrefix*.spdx, found $($spdxMatches.Count)"
	}
} elseif ($hasSlintPayload) {
	Check ([bool](-not ($files -match '(^|\|)Qt6.*\.dll$'))) 'Unexpected Qt6*.dll in Slint Windows MSI payload'
	Check ([bool](-not ($files -match '(^|\|)qwindows\.dll$'))) 'Unexpected qwindows.dll in Slint Windows MSI payload'
	Check ([bool]($files -match '(^|\|)Slint-Royalty-Free-2\.0\.txt$')) 'Missing required Slint-Royalty-Free-2.0.txt attribution in Slint Windows MSI payload'
} else {
	Check ([bool](-not ($files -match '(^|\|)Qt6.*\.dll$'))) 'Unexpected Qt6*.dll in pure C++23 Ultimate++ Windows MSI payload'
	Check ([bool](-not ($files -match '(^|\|)qwindows\.dll$'))) 'Unexpected qwindows.dll in pure C++23 Ultimate++ Windows MSI payload'
	Check ([bool](-not ($files -match '(^|\|)[Ss]lint.*\.dll$'))) 'Unexpected slint*.dll in Ultimate++ Windows MSI payload'
	Check ([bool]($files -match '(^|\|)UltimatePP-BSD-2-Clause\.txt$')) 'Missing required UltimatePP-BSD-2-Clause.txt attribution in Ultimate++ Windows MSI payload'
}

$registry = @(Rows 'SELECT `Key`, `Name`, `Value` FROM `Registry`' 3 | ForEach-Object { $_ -join '|' })
Check ($registry -contains 'Software\TenPandaBNM\7ZLAFStudio|InstallDirectory|[INSTALLFOLDER]') 'Install directory not persisted'
Check ($registry -contains 'Software\TenPandaBNM\7ZLAFStudio|OutputDirectory|[OUTPUTFOLDER]') 'Output directory not persisted'
Check ($registry -contains 'Software\TenPandaBNM\7ZLAFStudio|DefaultColorTheme|[DEFAULTCOLORTHEME]') 'DefaultColorTheme not persisted'
Check ($registry -contains 'Software\TenPandaBNM\7ZLAFStudio|DefaultEncoderMode|[DEFAULTENCODERMODE]') 'DefaultEncoderMode not persisted'
Check ($registry -contains 'Software\Classes\.7zlaf||TenPandaBNM.7ZLAFStudio.AudioFile') 'Missing .7zlaf ProgId association'
Check ($registry -contains 'Software\Classes\Directory\shell\7ZLAFStudio||Open folder in 7ZLAF Studio') 'Missing Explorer folder context menu entry'
Check ([bool](-not ($registry -match '\|PreviewInstalled\|'))) 'Unexpected legacy PreviewInstalled registry entry'

foreach ($table in @('InstallUISequence', 'InstallExecuteSequence')) {
	$sequence = @(Rows "SELECT ``Action``, ``Condition``, ``Sequence`` FROM ``$table``" 3)
	$actions = @{}
	foreach ($row in $sequence) { $actions[$row[0]] = $row }
	foreach ($action in @('AppSearch', 'SetINSTALLFOLDER', 'SetOUTPUTFOLDER', 'SetSystemMusicFolder', 'SetDefaultOutputFolder', 'CostFinalize')) {
		Check ($actions.ContainsKey($action)) "$action missing from $table"
	}
	foreach ($pair in @(
		@('SetINSTALLFOLDER', 'NOT INSTALLFOLDER AND SAVEDINSTALLFOLDER'),
		@('SetOUTPUTFOLDER', 'NOT OUTPUTFOLDER AND SAVEDOUTPUTFOLDER'),
		@('SetSystemMusicFolder', 'NOT OUTPUTFOLDER AND NOT SAVEDOUTPUTFOLDER AND SYSTEMMUSICFOLDER'),
		@('SetDefaultOutputFolder', 'NOT OUTPUTFOLDER AND NOT SAVEDOUTPUTFOLDER AND NOT SYSTEMMUSICFOLDER')
	)) {
		Check ($actions[$pair[0]][1] -eq $pair[1]) "Incorrect condition for $($pair[0]) in $table"
		Check (([int]$actions['AppSearch'][2] -lt [int]$actions[$pair[0]][2]) -and ([int]$actions[$pair[0]][2] -lt [int]$actions['CostFinalize'][2])) "Incorrect action order in $table"
	}
}

$sysDrive = if ($env:SystemDrive) { $env:SystemDrive } else { 'C:' }
$unpluggedDrive = 'Z:'
foreach ($letter in [char[]]([int][char]'Z'..[int][char]'G')) {
	$candDrive = "${letter}:"
	if (-not (Test-Path -LiteralPath "$candDrive\")) {
		$unpluggedDrive = $candDrive
		break
	}
}
$localAppData = [Environment]::GetFolderPath('LocalApplicationData')
if (-not $localAppData) { $localAppData = $env:LOCALAPPDATA }
$defaultInstall = Join-Path $localAppData 'Programs\7ZLAF Studio'
$defaultOutput = Join-Path $env:USERPROFILE 'Music'
Simulate '' '' '' '' '' $defaultInstall $defaultOutput
Simulate '' '' '' '' "$sysDrive\Redirected Music" $defaultInstall "$sysDrive\Redirected Music"
Simulate "$sysDrive\Saved App" "$sysDrive\Saved Audio" '' '' "$sysDrive\Redirected Music" "$sysDrive\Saved App" "$sysDrive\Saved Audio"
Simulate "$sysDrive\Saved App" "$sysDrive\Saved Audio" "$sysDrive\Override App" "$sysDrive\Override Audio" "$sysDrive\Redirected Music" "$sysDrive\Override App" "$sysDrive\Override Audio"
# Regression test for P1 5.1: saved output folder on an unplugged external drive must pass CostFinalize without Error 1327
Simulate "$sysDrive\Saved App" "$unpluggedDrive\UnpluggedDrive\7ZLAF Rips" '' '' "$sysDrive\Redirected Music" "$sysDrive\Saved App" "$unpluggedDrive\UnpluggedDrive\7ZLAF Rips"

# Simulate fresh-install defaults (Desktop/StartMenu/Assoc/ContextMenu/CLI on, ADDCLIPATH off, system theme, v6_standard)
SimulateOptions @{} @{
	'STARTMENUSHORTCUT'  = '1'
	'DESKTOPSHORTCUT'    = '1'
	'ASSOCIATE7ZLAF'     = '1'
	'EXPLORERCONTEXTMENU'= '1'
	'INSTALLCLI'         = '1'
	'ADDCLIPATH'         = ''
	'DEFAULTCOLORTHEME'  = 'system'
	'DEFAULTENCODERMODE' = 'v6_standard'
	'DEFAULTCDAUTOLOAD'  = '1'
	'DEFAULTONLINEART'   = '1'
}

# Simulate saved upgrade choices (unchecked DesktopShortcut="0", enabled AddCliPath="1", dark theme, v6_high)
SimulateOptions @{
	'SAVEDDESKTOPSHORTCUT'    = '0'
	'SAVEDADDCLIPATH'         = '1'
	'SAVEDDEFAULTCOLORTHEME'  = 'dark'
	'SAVEDDEFAULTENCODERMODE' = 'v6_high'
	'SAVEDDEFAULTCDAUTOLOAD'  = '0'
} @{
	'DESKTOPSHORTCUT'    = ''
	'ADDCLIPATH'         = '1'
	'DEFAULTCOLORTHEME'  = 'dark'
	'DEFAULTENCODERMODE' = 'v6_high'
	'DEFAULTCDAUTOLOAD'  = ''
}

# Simulate explicit unattended msiexec CLI overrides (DESKTOPSHORTCUT=0 ASSOCIATE7ZLAF=0 ADDCLIPATH=1 DEFAULTENCODERMODE=v6_potato)
SimulateOptions @{
	'SAVEDDESKTOPSHORTCUT'    = '1'
	'DESKTOPSHORTCUT'         = '0'
	'ASSOCIATE7ZLAF'          = '0'
	'ADDCLIPATH'              = '1'
	'DEFAULTENCODERMODE'      = 'v6_potato'
} @{
	'DESKTOPSHORTCUT'    = ''
	'ASSOCIATE7ZLAF'     = ''
	'ADDCLIPATH'         = '1'
	'DEFAULTENCODERMODE' = 'v6_potato'
}

Write-Output 'MSI database, wizard options, and read-only costing tests passed.'
