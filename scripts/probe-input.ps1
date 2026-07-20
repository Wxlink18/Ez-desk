param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',

    [string]$LogPath
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'common.ps1')
Set-EzDeskDotNetEnvironment

$repositoryRoot = Get-EzDeskRepositoryRoot
if ([string]::IsNullOrWhiteSpace($LogPath)) {
    $timestamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $LogPath = Join-Path $repositoryRoot "artifacts\logs\m4-input-$Configuration-$timestamp.log"
}
$resolvedLogPath = [System.IO.Path]::GetFullPath($LogPath)
[System.IO.Directory]::CreateDirectory((Split-Path -Parent $resolvedLogPath)) | Out-Null

$inputTests = Join-Path $repositoryRoot "artifacts\native\$Configuration\ezdesk_input_tests.exe"
$abiTests = Join-Path $repositoryRoot "artifacts\native\$Configuration\ezdesk_abi_c_smoke.exe"
$managedTests = Join-Path $repositoryRoot "tests\managed\EzDesk.Managed.SmokeTests\bin\$Configuration\net10.0-windows\EzDesk.Managed.SmokeTests.dll"
foreach ($required in @($inputTests, $abiTests, $managedTests)) {
    if (-not (Test-Path -LiteralPath $required)) { throw "Required probe artifact not found: $required" }
}

Start-Transcript -LiteralPath $resolvedLogPath -Force | Out-Null
try {
    Write-Host 'Running M4 native input security tests...' -ForegroundColor Cyan
    & $inputTests
    if ($LASTEXITCODE -ne 0) { throw "Native input security tests failed with exit code $LASTEXITCODE." }
    Write-Host 'Running M4 C ABI dry-run input test...' -ForegroundColor Cyan
    & $abiTests
    if ($LASTEXITCODE -ne 0) { throw "C ABI input test failed with exit code $LASTEXITCODE." }
    Write-Host 'Running M4 managed/native preview-session test...' -ForegroundColor Cyan
    Invoke-EzDeskCommand -FilePath (Get-EzDeskDotNet) -Arguments @($managedTests)
    Write-Output '{"stage":"M4","status":"passed","systemInjection":false,"securityTests":true,"cAbi":true,"managedInterop":true}'
}
finally {
    Stop-Transcript | Out-Null
}
Write-Host "M4 input probe passed; log: $resolvedLogPath" -ForegroundColor Green
