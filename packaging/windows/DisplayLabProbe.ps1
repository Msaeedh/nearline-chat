#requires -Version 5.1
<#
.SYNOPSIS
 Emits a redacted, read-only snapshot for the Nearline Windows second-display lab.
.DESCRIPTION
 Run from the local Windows PowerShell console before and after the lab steps.
 There is no installer, network access, capture, or display/policy change.
 Output is JSON on stdout. Unknown values do not qualify a driver for release.
#>
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
if ([Environment]::OSVersion.Platform -ne [PlatformID]::Win32NT) {
    throw 'This probe requires Windows.'
}

function Read-BootFlag([string]$BcdText, [string]$Name) {
    $escaped = [regex]::Escape($Name)
    $found = [regex]::Match($BcdText, "(?im)^\s*${escaped}\s+(\S+)")
    if (-not $found.Success) { return 'not-listed' }
    switch ($found.Groups[1].Value.ToLowerInvariant()) {
        'yes' { 'enabled'; break }
        'no'  { 'disabled'; break }
        default { 'unknown' } # Do not expose localized or unexpected values.
    }
}

$arch = if ($env:PROCESSOR_ARCHITEW6432) { $env:PROCESSOR_ARCHITEW6432 } else { $env:PROCESSOR_ARCHITECTURE }
$report = [ordered]@{
    schema = 1
    purpose = 'read-only-display-lab'
    utc = [DateTime]::UtcNow.ToString('o')
    operatingSystem = [ordered]@{ architecture = $arch; version = $null; build = $null; productType = $null; isWindows11X64Client = $null }
    trust = [ordered]@{
        secureBoot = 'unknown'; secureBootSource = 'unavailable'
        memoryIntegrityRunning = 'unknown'; kernelPolicyEnforcement = 'unknown'
        bcdRead = $false; testSigning = 'unknown'; noIntegrityChecks = 'unknown'
    }
    topology = [ordered]@{
        isRemoteSession = $null; enumeration = 'unavailable'; visibleDesktopScreenCount = $null
        screens = @(); nonOverlappingSecondaryCount = $null; windowsSettingsExtendCheckStillRequired = $true
    }
    vdd = [ordered]@{ driverInventoryRead = $false; matchingDisplayDrivers = @() }
    checks = [ordered]@{ changedSystem = $false; testedDriverInstall = $false; testedPhoneVideo = $false }
}

try {
    $os = Get-CimInstance -ClassName Win32_OperatingSystem
    $build = [int]$os.BuildNumber
    $type = [int]$os.ProductType
    $report.operatingSystem.version = [string]$os.Version
    $report.operatingSystem.build = $build
    $report.operatingSystem.productType = $type
    $report.operatingSystem.isWindows11X64Client = ($type -eq 1 -and $build -ge 22000 -and $arch -ieq 'AMD64')
} catch { }

try {
    $report.trust.secureBoot = if (Confirm-SecureBootUEFI) { 'enabled' } else { 'disabled' }
    $report.trust.secureBootSource = 'uefi'
} catch {
    try {
        $state = Get-ItemPropertyValue -Path 'HKLM:\SYSTEM\CurrentControlSet\Control\SecureBoot\State' -Name 'UEFISecureBootEnabled'
        if ($state -in @(0,1)) {
            $report.trust.secureBoot = if ($state -eq 1) { 'enabled' } else { 'disabled' }
            $report.trust.secureBootSource = 'windows-registry'
        }
    } catch { }
}
try {
    $guard = Get-CimInstance -Namespace 'root\Microsoft\Windows\DeviceGuard' -ClassName Win32_DeviceGuard
    if ($null -ne $guard.SecurityServicesRunning) {
        $report.trust.memoryIntegrityRunning = if ($guard.SecurityServicesRunning -contains 2) { 'enabled' } else { 'not-running' }
    }
    $report.trust.kernelPolicyEnforcement = switch ($guard.CodeIntegrityPolicyEnforcementStatus) {
        0 { 'off' } 1 { 'audit' } 2 { 'enforced' } default { 'unknown' }
    }
} catch { }
try {
    # Query only the currently booted entry. No raw boot data is emitted.
    $bcdExe = Join-Path ([Environment]::SystemDirectory) 'bcdedit.exe'
    $PSNativeCommandUseErrorActionPreference = $false
    $bcdOut = & $bcdExe /enum '{current}' 2>$null
    if ($LASTEXITCODE -eq 0 -and $bcdOut) {
        $report.trust.bcdRead = $true
        $raw = $bcdOut -join "`n"
        $report.trust.testSigning = Read-BootFlag $raw 'testsigning'
        $report.trust.noIntegrityChecks = Read-BootFlag $raw 'nointegritychecks'
    }
} catch { }

try {
    Add-Type -AssemblyName System.Windows.Forms
    $report.topology.isRemoteSession = [System.Windows.Forms.SystemInformation]::TerminalServerSession
    $desktop = @([System.Windows.Forms.Screen]::AllScreens)
    $report.topology.visibleDesktopScreenCount = $desktop.Count
    $report.topology.enumeration = 'windows-forms-current-desktop'
    $separateCount = 0
    $index = 0
    foreach ($s in $desktop) {
        $index++
        $bounds = $s.Bounds
        $overlap = $false
        foreach ($other in $desktop) {
            if ($other.DeviceName -ne $s.DeviceName -and $bounds.IntersectsWith($other.Bounds)) { $overlap = $true }
        }
        if (-not $s.Primary -and -not $overlap -and $bounds.Width -gt 0 -and $bounds.Height -gt 0) { $separateCount++ }
        $report.topology.screens += [ordered]@{
            index = $index; primary = [bool]$s.Primary; x = $bounds.X; y = $bounds.Y
            width = $bounds.Width; height = $bounds.Height; overlapsOther = $overlap
        }
    }
    $report.topology.nonOverlappingSecondaryCount = $separateCount
} catch { }

try {
    $matches = Get-CimInstance -ClassName Win32_PnPSignedDriver -Filter "DeviceClass = 'DISPLAY'" |
        Where-Object { $_.DeviceID -match '(^|\\)MttVDD(\\|$)' -or $_.DriverProviderName -eq 'MikeTheTech' }
    $report.vdd.driverInventoryRead = $true
    foreach ($driver in $matches) {
        $report.vdd.matchingDisplayDrivers += [ordered]@{
            version = [string]$driver.DriverVersion; reportsSigned = $driver.IsSigned
        }
    }
} catch { }

ConvertTo-Json -InputObject $report -Depth 7
