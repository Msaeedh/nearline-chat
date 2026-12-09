$ErrorActionPreference = 'Stop'
# Verify only. This job never runs an upstream script or installs anything.
$uri = 'https://github.com/VirtualDrivers/Virtual-Display-Driver/releases/download/26.12.3/VirtualDisplayDriver-x64.Driver.Only.zip'
$expected = '9238068c6288e05445381e7bfb111d71e1a554d44f5f9293d5156d181c83c066'
$root = Join-Path ([System.IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString())
New-Item -ItemType Directory -Path $root | Out-Null
$zip = Join-Path $root 'driver.zip'
$contents = Join-Path $root 'catalog'
Invoke-WebRequest -Uri $uri -OutFile $zip
if ((Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash -ine $expected) {
    throw 'Pinned third-party driver archive digest does not match; review before proceeding.'
}
Expand-Archive -LiteralPath $zip -DestinationPath $contents
$winKits = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'
$tool = Get-ChildItem -Path (Join-Path $winKits '*\x64\signtool.exe') -File |
    Sort-Object { [version]$_.Directory.Parent.Name } -Descending | Select-Object -First 1
if (-not $tool) { throw 'Windows SDK x64 SignTool not found.' }
function OneFile([string]$name) {
    $items = @(Get-ChildItem -LiteralPath $contents -Recurse -File -Filter $name)
    if ($items.Count -ne 1) { throw "Expected one catalog member: $name." }
    return $items[0].FullName
}
$catalog = OneFile 'MttVDD.cat'
foreach ($name in @('MttVDD.inf', 'MttVDD.dll')) {
    $member = OneFile $name
    & $tool.FullName verify /kp /v /c $catalog $member
    if ($LASTEXITCODE -ne 0) { throw "Driver policy/catalog verification failed for ${name}: $LASTEXITCODE." }
}
Write-Output 'Pinned files passed catalog validation. This is not a driver install, display, or stock-Windows runtime test.'
