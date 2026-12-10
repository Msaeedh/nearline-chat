# Verification only. Does not stage, install, or execute the candidate.
param([string]$Archive)
$ErrorActionPreference = 'Stop'
$uri = 'https://github.com/VirtualDrivers/Virtual-Audio-Driver/releases/download/25.7.14/Virtual.Audio.Driver.Signed.-.25.7.14.zip'
$sha256 = 'dd10560994de65a7e587fb8b93c0d7e9838292d9c3566a0976c2786d727292bd'
$root = Join-Path ([System.IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString())
New-Item -ItemType Directory -Path $root | Out-Null
try {
    if (-not $Archive) {
        $Archive = Join-Path $root 'audio-driver.zip'
        Invoke-WebRequest -Uri $uri -OutFile $Archive -TimeoutSec 90
    }
    if ((Get-FileHash -LiteralPath $Archive -Algorithm SHA256).Hash -ine $sha256) {
        throw 'Virtual microphone archive differs from the exact reviewed candidate.'
    }
    $contents = Join-Path $root 'reviewed-package'
    Expand-Archive -LiteralPath $Archive -DestinationPath $contents
    $kit = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'
    $tool = Get-ChildItem -Path (Join-Path $kit '*\x64\signtool.exe') -File |
        Sort-Object { [version]$_.Directory.Parent.Name } -Descending | Select-Object -First 1
    if (-not $tool) { throw 'Windows SDK x64 SignTool not found.' }
    $members = @(Get-ChildItem -LiteralPath $contents -Recurse -File)
    if ($members.Count -ne 3) { throw 'Expected exactly the three reviewed driver members.' }
    function Get-Member([string]$name) {
        $matchesByName = @($members | Where-Object Name -ieq $name)
        if ($matchesByName.Count -ne 1) { throw "Expected one member named ${name}." }
        $matchesByName[0].FullName
    }
    $catalog = Get-Member 'virtualaudiodriver.cat'
    $failed = $false
    # Compare general Authenticode and kernel driver policy; the latter is
    # material for this package's kernel-mode SYS. Neither check installs it.
    $PSNativeCommandUseErrorActionPreference = $false
    foreach ($policy in '/pa', '/kp') {
        foreach ($name in 'VirtualAudioDriver.inf', 'VirtualAudioDriver.sys') {
            $member = Get-Member $name
            Write-Output "Verify ${name} against catalog using ${policy}"
            & $tool.FullName verify $policy /v /c $catalog $member
            $code = $LASTEXITCODE
            Write-Output "SignTool ${policy} ${name} exit: ${code}"
            $failed = $failed -or ($code -ne 0)
        }
    }
    if ($failed) { throw 'One or more catalog checks failed. Do not bundle this candidate.' }
    Write-Output 'Static candidate checks passed. Stock Windows installation and audio routing were not tested.'
}
finally {
    Remove-Item -LiteralPath $root -Recurse -Force
}
