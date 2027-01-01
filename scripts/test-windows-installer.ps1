# Silently installs, verifies, reinstalls, and uninstalls a
# Keystack-<version>-windows-x64-setup.exe into an isolated directory with
# /TASKS="" so the user's PATH and Run registry value are not modified.
#
#   scripts/test-windows-installer.ps1 `
#     -InstallerPath dist\Keystack-0.1.0-windows-x64-setup.exe `
#     -ExpectedVersion 0.1.0 -ExpectedChannel dev [-RequireSigned] [-InstallDir <dir>]
#
# Note: Inno Setup still writes the per-user Apps & Features entry, Start Menu
# shortcut, and HKCU\Software\Classes\switchblade-studio URL protocol key during the
# test, then removes them on uninstall. The script refuses to run if any
# already exists so it never clobbers a real install.
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string]$InstallerPath,
    [Parameter(Mandatory)] [string]$ExpectedVersion,
    [Parameter(Mandatory)] [string]$ExpectedChannel,
    [switch]$RequireSigned,
    [string]$InstallDir
)
$ErrorActionPreference = 'Stop'

if (-not (Test-Path -LiteralPath $InstallerPath -PathType Leaf)) {
    throw "Installer not found: $InstallerPath"
}
$InstallerPath = (Resolve-Path -LiteralPath $InstallerPath).Path

$tempBase = if ($env:RUNNER_TEMP) { $env:RUNNER_TEMP } else { [IO.Path]::GetTempPath() }
if (-not $InstallDir) {
    $InstallDir = Join-Path $tempBase ('keystack-installer-test-' + [guid]::NewGuid().ToString('N'))
} else {
    $InstallDir = [IO.Path]::GetFullPath($InstallDir)
}
$InstallDir = $InstallDir.TrimEnd('\')

$logs = Join-Path $tempBase 'keystack-installer-logs'
New-Item -ItemType Directory -Force -Path $logs | Out-Null

$uninstallKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\{A6974C5A-35DB-4F3E-B84A-0B02E04E5393}_is1'
$shortcut = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs\Keystack.lnk'
$runKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$protocolKey = 'HKCU:\Software\Classes\switchblade-studio'

if (Test-Path -LiteralPath $InstallDir) {
    throw "InstallDir already exists: $InstallDir"
}
if (Test-Path -LiteralPath $uninstallKey) {
    throw "Keystack uninstall key already exists ($uninstallKey); refusing to overwrite a real install."
}
if (Test-Path -LiteralPath $shortcut) {
    throw "Start Menu shortcut already exists ($shortcut); refusing to overwrite a real install."
}
if (Test-Path -LiteralPath $protocolKey) {
    throw "switchblade-studio:// protocol key already exists ($protocolKey); refusing to overwrite a real install."
}

function Get-RawUserPath {
    $key = Get-Item -LiteralPath 'HKCU:\Environment' -ErrorAction SilentlyContinue
    if (-not $key) { return $null }
    $key.GetValue('Path', $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
}

function Get-RunValue {
    (Get-ItemProperty -LiteralPath $runKey -Name 'Keystack' -ErrorAction SilentlyContinue).Keystack
}

function Check([bool]$Condition, [string]$Message) {
    if (-not $Condition) {
        throw "FAIL: $Message (logs: $logs)"
    }
    Write-Output "ok - $Message"
}

function Run-Setup([string]$Name) {
    $logPath = Join-Path $logs "$Name.log"
    $process = Start-Process -FilePath $InstallerPath -Wait -PassThru -ArgumentList @(
        '/VERYSILENT',
        '/SUPPRESSMSGBOXES',
        '/NORESTART',
        "/DIR=`"$InstallDir`"",
        '/TASKS=""',
        "/LOG=`"$logPath`""
    )
    $process.ExitCode
}

function Assert-Signed([string]$Path, [string]$Label) {
    $sig = Get-AuthenticodeSignature -LiteralPath $Path
    Check ($sig.Status -eq 'Valid') "$Label has a valid Authenticode signature ($($sig.Status))"
    Check ($null -ne $sig.TimeStamperCertificate) "$Label signature has a timestamp certificate"
    Check ($sig.SignerCertificate.Subject -match 'Anomaly Innovations') "$Label is signed by Anomaly Innovations ($($sig.SignerCertificate.Subject))"
}

function Get-InstalledVersion([string]$ComPath) {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $PSNativeCommandUseErrorActionPreference = $false
    try {
        $out = @(& $ComPath --version 2>&1 | ForEach-Object { "$_" }) -join "`n"
        $code = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $prev
    }
    [pscustomobject]@{ ExitCode = $code; Text = $out.Trim("`r", "`n") }
}

$installedExe = Join-Path $InstallDir 'keystack.exe'
$installedCom = Join-Path $InstallDir 'keystack.com'
$installedJs = Join-Path $InstallDir 'keystack-js.exe'
$installedIcons = Join-Path $InstallDir 'icons'
$installedLicense = Join-Path $InstallDir 'LICENSE'
$installedBwasmLicense = Join-Path $InstallDir 'LICENSE.bwasm'
$uninstaller = Join-Path $InstallDir 'uninstall\unins000.exe'
$expectedBanner = "keystack $ExpectedVersion ($ExpectedChannel)"

$pathBefore = Get-RawUserPath
$runBefore = Get-RunValue

# 1. Silent install.
$installExit = Run-Setup 'install'
Check ($installExit -eq 0) "silent install exits 0 (got $installExit)"
Check (Test-Path -LiteralPath $installedExe -PathType Leaf) 'keystack.exe is installed'
Check (Test-Path -LiteralPath $installedCom -PathType Leaf) 'keystack.com is installed beside keystack.exe'
Check (Test-Path -LiteralPath $installedJs -PathType Leaf) 'keystack-js.exe is installed beside keystack.exe'
$installedCrt = Join-Path $InstallDir 'vcruntime140.dll'
Check (Test-Path -LiteralPath $installedCrt -PathType Leaf) 'vcruntime140.dll is installed beside keystack.exe'
$crtSig = Get-AuthenticodeSignature -LiteralPath $installedCrt
Check ($crtSig.Status -eq 'Valid' -and $crtSig.SignerCertificate.Subject -match 'O=Microsoft Corporation') "vcruntime140.dll is signed by Microsoft ($($crtSig.Status))"
Check (Test-Path -LiteralPath (Join-Path $InstallDir 'LICENSE.psychoscript') -PathType Leaf) 'JS runtime notices are installed'
Check (Test-Path -LiteralPath $installedIcons -PathType Container) 'icons directory is installed'
$iconFiles = @(Get-ChildItem -LiteralPath $installedIcons -Filter '*.png' -File)
Check ($iconFiles.Count -gt 0) "icons directory contains PNG assets ($($iconFiles.Count))"
Check (Test-Path -LiteralPath $installedLicense -PathType Leaf) 'LICENSE is installed'
Check (Test-Path -LiteralPath $installedBwasmLicense -PathType Leaf) 'LICENSE.bwasm is installed'
foreach ($notice in @('LICENSE.solar', 'LICENSE.bloodcast')) {
    Check (Test-Path -LiteralPath (Join-Path $InstallDir $notice) -PathType Leaf) "$notice is installed"
}
Check (Test-Path -LiteralPath $uninstaller -PathType Leaf) 'uninstall\unins000.exe is installed'

Check (Test-Path -LiteralPath $shortcut -PathType Leaf) 'Start Menu shortcut is created'
$link = (New-Object -ComObject WScript.Shell).CreateShortcut($shortcut)
Check ($link.TargetPath -eq $installedExe) "Start Menu shortcut targets keystack.exe ($($link.TargetPath))"

Check (Test-Path -LiteralPath $uninstallKey) 'Apps & Features entry exists'
$entry = Get-ItemProperty -LiteralPath $uninstallKey
Check ($entry.DisplayName -eq 'Keystack') "Apps & Features DisplayName is Keystack ($($entry.DisplayName))"
Check ($entry.DisplayVersion -eq $ExpectedVersion) "Apps & Features DisplayVersion is $ExpectedVersion ($($entry.DisplayVersion))"
$recordedUninstaller = ($entry.UninstallString -replace '"', '')
Check ($recordedUninstaller -eq $uninstaller) "UninstallString points to uninstall\unins000.exe ($recordedUninstaller)"

Check (Test-Path -LiteralPath $protocolKey) 'switchblade-studio:// protocol key is created'
$protoItem = Get-Item -LiteralPath $protocolKey
Check ($protoItem.GetValue('') -ceq 'URL:Keystack Protocol') "switchblade-studio:// default value is URL:Keystack Protocol ($($protoItem.GetValue('')))"
Check (($protoItem.GetValueNames() -contains 'URL Protocol') -and ($protoItem.GetValue('URL Protocol') -ceq '')) 'switchblade-studio:// URL Protocol value is empty string'
$protoIcon = (Get-Item -LiteralPath "$protocolKey\DefaultIcon").GetValue('')
Check ($protoIcon -ceq "$installedExe,0") "switchblade-studio:// DefaultIcon targets keystack.exe,0 ($protoIcon)"
$expectedProtoCmd = "`"$installedExe`" `"%1`""
$protoCmd = (Get-Item -LiteralPath "$protocolKey\shell\open\command").GetValue('')
Check ($protoCmd -ceq $expectedProtoCmd) "switchblade-studio:// shell\open\command matches ($protoCmd)"

Check ((Get-RawUserPath) -ceq $pathBefore) '/TASKS="" leaves user PATH unchanged'
Check ((Get-RunValue) -ceq $runBefore) '/TASKS="" leaves Run\Keystack unchanged'

# 2. Version banner via the console shim.
$ver = Get-InstalledVersion $installedCom
Check ($ver.ExitCode -eq 0) "keystack.com --version exits 0 (got $($ver.ExitCode))"
Check ($ver.Text -ceq $expectedBanner) "keystack.com --version reports '$expectedBanner' (got '$($ver.Text)')"

# 3. Optional Authenticode checks (including the embedded setup engine / uninstaller).
if ($RequireSigned) {
    Assert-Signed $installedExe 'keystack.exe'
    Assert-Signed $installedCom 'keystack.com'
    Assert-Signed $installedJs 'keystack-js.exe'
    Assert-Signed $uninstaller 'uninstall\unins000.exe'
}

# 4. Silent reinstall / upgrade over the existing install.
$reinstallExit = Run-Setup 'reinstall'
Check ($reinstallExit -eq 0) "silent reinstall exits 0 (got $reinstallExit)"
Check (Test-Path -LiteralPath $installedExe -PathType Leaf) 'keystack.exe remains after reinstall'
Check (Test-Path -LiteralPath $installedCom -PathType Leaf) 'keystack.com remains after reinstall'
Check (Test-Path -LiteralPath $uninstaller -PathType Leaf) 'uninstall\unins000.exe remains after reinstall'
Check ((Get-Item -LiteralPath "$protocolKey\shell\open\command").GetValue('') -ceq $expectedProtoCmd) 'switchblade-studio:// protocol command remains after reinstall'
$verAfter = Get-InstalledVersion $installedCom
Check ($verAfter.ExitCode -eq 0 -and $verAfter.Text -ceq $expectedBanner) "keystack.com --version still reports '$expectedBanner' after reinstall"

# 5. Simulate leftover in-app updater files so [UninstallDelete] is exercised.
foreach ($leftover in @('keystack.exe.old', 'keystack.exe.new', 'keystack.com.old', 'keystack.com.new', '.switchblade-update-1-1.exe')) {
    Set-Content -LiteralPath (Join-Path $InstallDir $leftover) -Value '' -NoNewline
}

# 6. Silent uninstall.
$uninstallLog = Join-Path $logs 'uninstall.log'
$uninstProc = Start-Process -FilePath $uninstaller -Wait -PassThru -ArgumentList @(
    '/VERYSILENT',
    '/SUPPRESSMSGBOXES',
    '/NORESTART',
    "/LOG=`"$uninstallLog`""
)
Check ($uninstProc.ExitCode -eq 0) "silent uninstall exits 0 (got $($uninstProc.ExitCode))"

# Inno Setup's uninstaller completes from a temporary copy of itself, so wait
# briefly for the registry key and install directory to disappear.
$deadline = (Get-Date).AddSeconds(60)
while (((Test-Path -LiteralPath $uninstallKey) -or (Test-Path -LiteralPath $protocolKey) -or (Test-Path -LiteralPath $InstallDir)) -and (Get-Date) -lt $deadline) {
    Start-Sleep -Milliseconds 250
}
Check (-not (Test-Path -LiteralPath $uninstallKey)) 'Apps & Features entry is removed'
Check (-not (Test-Path -LiteralPath $protocolKey)) 'switchblade-studio:// protocol key is removed'
Check (-not (Test-Path -LiteralPath $shortcut)) 'Start Menu shortcut is removed'
Check (-not (Test-Path -LiteralPath $InstallDir)) "install directory is removed ($InstallDir)"
Check ((Get-RawUserPath) -ceq $pathBefore) 'uninstall leaves user PATH unchanged'

$global:LASTEXITCODE = 0
Write-Output "Installer $([IO.Path]::GetFileName($InstallerPath)) passed."
