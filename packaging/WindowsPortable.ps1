param(
    [Parameter(Mandatory = $true)][ValidatePattern('^[0-9A-Za-z][0-9A-Za-z.-]*$')][string]$Version,
    [string]$OutputDirectory,
    [switch]$SkipLaunchCheck,
    [switch]$SkipRegressionChecks
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (-not $OutputDirectory) { $OutputDirectory = Join-Path $root 'out/release' }
if (-not $env:QT_ROOT_DIR) { throw 'Set QT_ROOT_DIR to the Qt 6.8.3 msvc2022_64 kit.' }
$qt = (Resolve-Path $env:QT_ROOT_DIR).Path
$sslRoot = if ($env:NEARLINE_WINDOWS_OPENSSL_DIR) { $env:NEARLINE_WINDOWS_OPENSSL_DIR } else { Join-Path $env:ProgramFiles 'OpenSSL' }
$ssl = (Resolve-Path $sslRoot).Path
if (-not (Test-Path (Join-Path $ssl 'include/openssl/evp.h'))) { throw 'Set NEARLINE_WINDOWS_OPENSSL_DIR to an x64 OpenSSL 3 SDK with headers and dynamic import libraries.' }
$sslBin = Join-Path $ssl 'bin'
foreach ($file in @('libcrypto-3-x64.dll', 'libssl-3-x64.dll')) {
    if (-not (Test-Path (Join-Path $sslBin $file))) { throw "Missing OpenSSL x64 runtime: $file" }
}
$build = Join-Path $root 'build-windows'
$stage = Join-Path $root 'build-windows/portable/NearlineChat'
if (Test-Path $stage) { throw 'Use a fresh build directory or remove the previous portable stage.' }

$opensslCommand = Join-Path $sslBin 'openssl.exe'
$accountTestOptions = @()
if (Test-Path $opensslCommand) { $accountTestOptions += "-DNEARLINE_OPENSSL_COMMAND=$opensslCommand" }
$configureTests = if ($SkipRegressionChecks) { 'OFF' } else { 'ON' }
$explorerExperiment = if ($env:NEARLINE_EXPLORER_EXPERIMENT -eq 'ON') { 'ON' } else { 'OFF' }
& cmake -S $root -B $build -G 'Visual Studio 17 2022' -A x64 "-DCMAKE_PREFIX_PATH=$qt" "-DOPENSSL_ROOT_DIR=$ssl" -DOPENSSL_USE_STATIC_LIBS=OFF "-DBUILD_TESTING=$configureTests" "-DNEARLINE_EXPLORER_EXPERIMENT=$explorerExperiment" @accountTestOptions
if ($LASTEXITCODE) { throw 'Configure failed' }
# Build the app and every configured test target, so additions are never omitted.
& cmake --build $build --config Release --parallel
if ($LASTEXITCODE) { throw 'Build failed' }
if (-not $SkipRegressionChecks) {
    & (Join-Path $root 'tests/windows_display_lab_probe_test.ps1')
    $testPath = $env:PATH
    $testStderr = $env:QT_FORCE_STDERR_LOGGING
    try {
        $env:PATH = "$(Join-Path $qt 'bin');$sslBin;$testPath"
        $env:QT_FORCE_STDERR_LOGGING = '1'
        # Fail fast on the real-pointer UI smoke before long identity/network tests.
        & ctest --test-dir $build -C Release --output-on-failure --no-tests=error -R '^nearline-qml-chat-layout$'
        if ($LASTEXITCODE) { throw 'Nearby chat gesture regression check failed' }
        # Run every configured Nearline test, including new acceptance tests.
        & ctest --test-dir $build -C Release --output-on-failure --no-tests=error -R '^nearline-'
        if ($LASTEXITCODE) { throw 'One or more Nearline regression checks failed' }
    } finally {
        $env:PATH = $testPath
        $env:QT_FORCE_STDERR_LOGGING = $testStderr
    }
}
$binaries = @(Get-ChildItem -Path $build -Filter NearlineChat.exe -File -Recurse)
if ($binaries.Count -ne 1) { throw "Expected one NearlineChat.exe, found $($binaries.Count)" }
New-Item -ItemType Directory -Force -Path $stage, $OutputDirectory | Out-Null
$exe = Join-Path $stage 'NearlineChat.exe'
Copy-Item $binaries[0].FullName $exe
if ($explorerExperiment -eq 'ON') {
    $lab = Join-Path $env:RUNNER_TEMP 'NearlineExplorerLab.exe'
    if (-not (Test-Path $lab -PathType Leaf)) { throw 'Build the Explorer lab worker before packaging this test.' }
    Copy-Item $lab $stage
    $notice = Join-Path ((& go env GOMODCACHE).Trim()) 'github.com/winfsp/cgofuse@v1.6.0/LICENSE.txt'
    if (-not (Test-Path $notice -PathType Leaf)) { throw 'WinFsp wrapper notice was not found.' }
    Copy-Item $notice (Join-Path $stage 'CGOFuse-License.txt')
}
if ($Version -match '^v(\d+\.\d+\.\d+)$') {
    $expectedVersion = $Matches[1]
    $actualVersion = [System.Diagnostics.FileVersionInfo]::GetVersionInfo($exe).ProductVersion
    if ($actualVersion -ne $expectedVersion) { throw "Packaged Windows build says $actualVersion, expected $expectedVersion" }
}
& (Join-Path $qt 'bin/windeployqt.exe') --release --no-compiler-runtime --qmldir (Join-Path $root 'qml') $exe
if ($LASTEXITCODE) { throw 'windeployqt failed' }
$sslPlugins = Join-Path $stage 'tls'
New-Item -ItemType Directory -Force -Path $sslPlugins | Out-Null
Copy-Item (Join-Path $qt 'plugins/tls/qopensslbackend.dll') $sslPlugins -Force
Copy-Item (Join-Path $sslBin 'libcrypto-3-x64.dll') $stage -Force
Copy-Item (Join-Path $sslBin 'libssl-3-x64.dll') $stage -Force

$vswhere = "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if ($LASTEXITCODE -or -not $vs) { throw 'MSVC x64 runtime was not located' }
$runtime = Get-ChildItem (Join-Path $vs 'VC/Redist/MSVC') -Directory |
    Where-Object { Test-Path (Join-Path $_.FullName 'x64/Microsoft.VC143.CRT') } |
    Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
if (-not $runtime) { throw 'MSVC 143 app-local redistributables are missing' }
Copy-Item (Join-Path $runtime.FullName 'x64/Microsoft.VC143.CRT/*.dll') $stage
foreach ($required in @('Qt6Core.dll','Qt6Network.dll','Qt6Qml.dll','Qt6Quick.dll','platforms/qwindows.dll','msvcp140.dll','vcruntime140.dll')) {
    if (-not (Test-Path (Join-Path $stage $required))) { throw "Missing runtime file: $required" }
}
foreach ($document in @('README.md','LICENSE')) {
    if (Test-Path (Join-Path $root $document)) { Copy-Item (Join-Path $root $document) $stage }
}
Copy-Item (Join-Path $PSScriptRoot 'ThirdPartyNotices.txt') $stage
Copy-Item (Join-Path $PSScriptRoot 'licenses') $stage -Recurse
$hardwareLab = Join-Path $stage 'HardwareLab'
New-Item -ItemType Directory -Force -Path $hardwareLab | Out-Null
Copy-Item (Join-Path $PSScriptRoot 'windows/DisplayLabProbe.ps1') $hardwareLab
Copy-Item (Join-Path $root 'docs/nearline-display-lab.md') $hardwareLab
Copy-Item (Join-Path $root 'docs/nearline-vb-cable-setup.md') $hardwareLab


if (-not $SkipLaunchCheck) {
    $oldPath = $env:PATH
    $oldQpa = $env:QT_PLUGIN_PATH
    $oldPlatform = $env:QT_QPA_PLATFORM
    $oldStderr = $env:QT_FORCE_STDERR_LOGGING
    $oldQuickBackend = $env:QT_QUICK_BACKEND
    $oldQml = $env:QML_IMPORT_PATH
    $oldQml2 = $env:QML2_IMPORT_PATH
    try {
        $env:PATH = "$env:SystemRoot/System32;$env:SystemRoot"
        $env:QT_PLUGIN_PATH = ''
        $env:QT_QUICK_BACKEND = 'software'
        $env:QML_IMPORT_PATH = ''
        $env:QML2_IMPORT_PATH = ''
        $env:QT_FORCE_STDERR_LOGGING = '1'
        $offscreen = Join-Path $qt 'plugins/platforms/qoffscreen.dll'
        if (Test-Path $offscreen) {
            Copy-Item $offscreen (Join-Path $stage 'platforms/qoffscreen.dll') -Force
            $env:QT_QPA_PLATFORM = 'offscreen'
        }
        $smokeLog = Join-Path $build 'portable-smoke-stderr.txt'
        $process = Start-Process -FilePath $exe -ArgumentList @('--smoke','--chat-layout-preview') -WorkingDirectory $stage -RedirectStandardError $smokeLog -PassThru
        if (-not $process.WaitForExit(30000)) {
            Stop-Process -Id $process.Id -ErrorAction SilentlyContinue
            Get-Content -Path $smokeLog -ErrorAction SilentlyContinue
            throw 'Portable app smoke check timed out.'
        }
        if ($process.ExitCode -ne 0) {
            Get-Content -Path $smokeLog -ErrorAction SilentlyContinue
            throw "Portable app failed its chat and secure transport startup check (code $($process.ExitCode))."
        }
    } finally {
        $env:PATH = $oldPath
        $env:QT_PLUGIN_PATH = $oldQpa
        $env:QT_QPA_PLATFORM = $oldPlatform
        $env:QT_FORCE_STDERR_LOGGING = $oldStderr
        $env:QT_QUICK_BACKEND = $oldQuickBackend
        $env:QML_IMPORT_PATH = $oldQml
        $env:QML2_IMPORT_PATH = $oldQml2
    }
}
$name = "NearlineChat-$Version-windows-x64.zip"
$zip = Join-Path $OutputDirectory $name
Compress-Archive -LiteralPath $stage -DestinationPath $zip -Force
# Query the actual ZIP rather than relying on an SDK-linked launch. Disposable
# old-format data is created and migrated inside the executable probe.
if (-not $SkipLaunchCheck) {
    $proofDir = Join-Path $build ('indexed-storage-zip-proof-' + [guid]::NewGuid().ToString('N'))
    Expand-Archive -LiteralPath $zip -DestinationPath $proofDir -Force
    $proofExes = @(Get-ChildItem -Path $proofDir -Recurse -File -Filter 'NearlineChat.exe')
    if ($proofExes.Count -ne 1) { throw 'Expected one app executable in portable ZIP' }
    $proofExe = $proofExes[0].FullName
    $proofFolder = Split-Path -Parent $proofExe
    if (!(Test-Path (Join-Path $proofFolder 'sqldrivers/qsqlite.dll'))) { throw 'Portable ZIP is missing QSQLITE driver' }
    $savedPath = $env:PATH; $savedPlugins = $env:QT_PLUGIN_PATH; $savedPlatform = $env:QT_QPA_PLATFORM
    try {
        $env:PATH = "$env:SystemRoot/System32;$env:SystemRoot"; $env:QT_PLUGIN_PATH = ''
        if (Test-Path (Join-Path $proofFolder 'platforms/qoffscreen.dll')) { $env:QT_QPA_PLATFORM = 'offscreen' }
        $process = Start-Process -FilePath $proofExe -ArgumentList @('--smoke','--sql-storage-preview') -WorkingDirectory $proofFolder -PassThru
        if (-not $process.WaitForExit(30000)) { Stop-Process -Id $process.Id -ErrorAction SilentlyContinue; throw 'Portable ZIP indexed-storage probe timed out' }
        if ($process.ExitCode -ne 0) { throw "Portable ZIP QSQLITE migration probe failed (code $($process.ExitCode))" }
    } finally { $env:PATH=$savedPath; $env:QT_PLUGIN_PATH=$savedPlugins; $env:QT_QPA_PLATFORM=$savedPlatform }
}

$hash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
Set-Content -LiteralPath "$zip.sha256" -Encoding ascii -Value "$hash  $name"
Write-Output "Portable x64 ZIP: $zip"
