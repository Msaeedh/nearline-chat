param([string]$ReportPath)

$ErrorActionPreference = 'Stop'
# Verify only. Never invoke an upstream installer, modify trust, or load a driver.
$version = '26.12.3'
$uri = "https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/download/$version/VirtualDisplayDriver-x64.Driver.Only.zip"
$expected = '9238068c6288e05445381e7bfb111d71e1a554d44f5f9293d5156d181c83c066'
$root = Join-Path ([System.IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString())
$zip = Join-Path $root 'driver.zip'
$contents = Join-Path $root 'catalog'
$report = [ordered]@{
    packageVersion = $version
    packageUrl = $uri
    expectedSha256 = $expected
    actualSha256 = $null
    checks = @()
    status = 'preflight-error'
    installationTested = $false
    releaseQualified = $false
}
function OneFile([string]$name) {
    $items = @(Get-ChildItem -LiteralPath $contents -Recurse -File -Filter $name)
    if ($items.Count -ne 1) { throw "Expected one catalog member: $name." }
    return $items[0].FullName
}
try {
    New-Item -ItemType Directory -Path $root | Out-Null
    Invoke-WebRequest -Uri $uri -OutFile $zip -TimeoutSec 60
    $report.actualSha256 = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($report.actualSha256 -ne $expected) {
        throw 'Pinned third-party driver archive digest does not match; review before proceeding.'
    }
    Expand-Archive -LiteralPath $zip -DestinationPath $contents
    $winKits = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits/10/bin'
    $tool = Get-ChildItem -Path (Join-Path $winKits '*/x64/signtool.exe') -File |
        Sort-Object { [version]$_.Directory.Parent.Name } -Descending | Select-Object -First 1
    if (-not $tool) { throw 'Windows SDK x64 SignTool not found.' }
    $catalog = OneFile 'MttVDD.cat'

    # Record both policies for both members. /pa proves membership AND default
    # Authenticode validation if successful; failure may be either. /kp is an
    # additional, stricter kernel-policy diagnostic, not a UMDF install test.
    $PSNativeCommandUseErrorActionPreference = $false
    foreach ($name in @('MttVDD.inf', 'MttVDD.dll')) {
        $member = OneFile $name
        foreach ($policy in @('/pa', '/kp')) {
            Write-Host "SignTool $policy /c: $name"
            & $tool.FullName verify $policy /v /c $catalog $member
            $result = $LASTEXITCODE
            $report.checks += [ordered]@{
                member = $name
                policy = $policy
                passed = ($result -eq 0)
                exitCode = $result
            }
        }
    }
    if ($report.checks | Where-Object { -not $_.passed }) {
        $report.status = 'verification-failed'
        throw 'One or more catalog checks failed. Do not treat this package as release-qualified.'
    }
    $report.status = 'catalog-checks-passed'
    Write-Output 'All catalog checks passed. Stock Windows install, Extend, capture, and cleanup remain untested.'
} catch {
    $report.error = $_.Exception.Message
    throw
} finally {
    try {
        $json = ConvertTo-Json -InputObject $report -Depth 5
        Write-Host $json
        if ($ReportPath) {
            Set-Content -LiteralPath $ReportPath -Value $json -Encoding utf8
        }
    } finally {
        if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Recurse -Force }
    }
}
