param([Parameter(Mandatory = $true)][string]$MsiPath)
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
function Simulate($savedInstall, $savedOutput, $requestedInstall, $requestedOutput, $systemMusic, $expectedInstall, $expectedOutput) {
	$session = $installer.GetType().InvokeMember('OpenPackage', 'InvokeMethod', $null, $installer, @($msi, 1))
	foreach ($pair in @(@('SAVEDINSTALLFOLDER', $savedInstall), @('SAVEDOUTPUTFOLDER', $savedOutput), @('SYSTEMMUSICFOLDER', $systemMusic), @('INSTALLFOLDER', $requestedInstall), @('OUTPUTFOLDER', $requestedOutput))) {
		if ($pair[1]) { Set-SessionProperty $session $pair[0] $pair[1] }
	}
	$actions = @(
		@('SetINSTALLFOLDER', 'NOT INSTALLFOLDER AND SAVEDINSTALLFOLDER'),
		@('SetOUTPUTFOLDER', 'NOT OUTPUTFOLDER AND SAVEDOUTPUTFOLDER'),
		@('SetSystemMusicFolder', 'NOT OUTPUTFOLDER AND NOT SAVEDOUTPUTFOLDER AND SYSTEMMUSICFOLDER'),
        @('SetDefaultOutputFolder', 'NOT OUTPUTFOLDER AND NOT SAVEDOUTPUTFOLDER AND NOT SYSTEMMUSICFOLDER')
	)
	foreach ($pair in $actions) {
		$condition = $session.GetType().InvokeMember('EvaluateCondition', 'InvokeMethod', $null, $session, @($pair[1]))
		if ($condition -eq 1) { Action $session $pair[0] }
	}
    foreach ($action in @('CostInitialize', 'FileCost', 'CostFinalize')) { Action $session $action }
    Check ((Property $session 'INSTALLFOLDER').TrimEnd('\') -eq $expectedInstall.TrimEnd('\')) 'Incorrect install directory resolution'
    Check ((Property $session 'OUTPUTFOLDER').TrimEnd('\') -eq $expectedOutput.TrimEnd('\')) 'Incorrect output directory resolution'
    [System.Runtime.InteropServices.Marshal]::FinalReleaseComObject($session) | Out-Null
}

$properties = @{}
Rows 'SELECT `Property`, `Value` FROM `Property`' 2 | ForEach-Object { $properties[$_[0]] = $_[1] }
Check ($properties['ProductName'] -eq '7ZLAF Studio 0.0.6.0beta 2 Media Hotfix 1 Preview') 'Incorrect beta installer product name'
Check ($properties['ProductVersion'] -eq '0.6.2') 'Incorrect numeric MSI product version'

$events = @(Rows 'SELECT `Dialog_`, `Control_`, `Event`, `Argument` FROM `ControlEvent`' 4 | ForEach-Object { $_ -join '|' })
Check ($events -contains 'InstallDirDlg|Next|NewDialog|OutputDirDlg') 'Missing output dialog navigation'
Check ($events -contains 'OutputDirDlg|Next|NewDialog|VerifyReadyDlg') 'Missing output dialog confirmation'
$shortcuts = @(Rows 'SELECT `Target` FROM `Shortcut`' 1 | ForEach-Object { $_[0] })
Check ($shortcuts -contains '[INSTALLFOLDER]7ZLAF Studio.exe') 'Missing production shortcut'
Check ($shortcuts -contains '[PREVIEWFOLDER]7ZLAF Qt Preview.exe') 'Missing preview shortcut'
$files = @(Rows 'SELECT `FileName` FROM `File`' 1 | ForEach-Object { $_[0] })
Check ([bool]($files -match '\|7ZLAF Studio\.exe$')) 'Missing production executable'
Check ([bool]($files -match '\|7ZLAF Qt Preview\.exe$')) 'Missing preview executable'
Check ([bool]($files -match '(^|\|)full-changelog\.html$')) 'Missing full master change log in Windows installer'
foreach ($name in @('zlaf-hwinfo.exe', 'lfreist-hwinfo-MIT.txt', 'PCI-IDS-LICENSE.txt', 'pci.ids-source.txt', 'ffmpeg.exe', 'ffprobe.exe', 'FFmpeg-LICENSE.txt')) {
    Check ([bool]($files -match ('(^|\|)' + [regex]::Escape($name) + '$'))) "Missing hardware detector or attribution: $name"
}
$registry = @(Rows 'SELECT `Name`, `Value` FROM `Registry`' 2 | ForEach-Object { $_ -join '|' })
Check ($registry -contains 'InstallDirectory|[INSTALLFOLDER]') 'Install directory not persisted'
Check ($registry -contains 'OutputDirectory|[OUTPUTFOLDER]') 'Output directory not persisted'
foreach ($table in @('InstallUISequence', 'InstallExecuteSequence')) {
    $sequence = @(Rows "SELECT ``Action``, ``Condition``, ``Sequence`` FROM ``$table``" 3)
    $actions = @{}
    foreach ($row in $sequence) { $actions[$row[0]] = $row }
    foreach ($action in @('AppSearch', 'SetINSTALLFOLDER', 'SetOUTPUTFOLDER', 'SetSystemMusicFolder', 'SetDefaultOutputFolder', 'CostFinalize')) {
        Check ($actions.ContainsKey($action)) "$action missing from $table"
    }
    foreach ($pair in @(@('SetINSTALLFOLDER', 'NOT INSTALLFOLDER AND SAVEDINSTALLFOLDER'), @('SetOUTPUTFOLDER', 'NOT OUTPUTFOLDER AND SAVEDOUTPUTFOLDER'), @('SetSystemMusicFolder', 'NOT OUTPUTFOLDER AND NOT SAVEDOUTPUTFOLDER AND SYSTEMMUSICFOLDER'),
        @('SetDefaultOutputFolder', 'NOT OUTPUTFOLDER AND NOT SAVEDOUTPUTFOLDER AND NOT SYSTEMMUSICFOLDER'))) {
        Check ($actions[$pair[0]][1] -eq $pair[1]) "Incorrect condition for $($pair[0]) in $table"
        Check (([int]$actions['AppSearch'][2] -lt [int]$actions[$pair[0]][2]) -and ([int]$actions[$pair[0]][2] -lt [int]$actions['CostFinalize'][2])) "Incorrect action order in $table"
    }
}
$defaultInstall = Join-Path $env:LOCALAPPDATA 'Programs\7ZLAF Studio'
$defaultOutput = Join-Path $env:USERPROFILE 'Music'
Simulate '' '' '' '' '' $defaultInstall $defaultOutput
Simulate '' '' '' '' 'D:\Redirected Music' $defaultInstall 'D:\Redirected Music'
Simulate 'C:\Saved App' 'D:\Saved Audio' '' '' 'D:\Redirected Music' 'C:\Saved App' 'D:\Saved Audio'
Simulate 'C:\Saved App' 'D:\Saved Audio' 'C:\Override App' 'D:\Override Audio' 'D:\Redirected Music' 'C:\Override App' 'D:\Override Audio'
Write-Output 'MSI database and read-only costing tests passed.'
