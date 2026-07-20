param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Debug',

    [switch]$SkipBuild
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'common.ps1')
Set-EzDeskDotNetEnvironment

$repositoryRoot = Get-EzDeskRepositoryRoot
$cmake = Get-EzDeskCMake
$dotnet = Get-EzDeskDotNet
$nativePreset = if ($Configuration -eq 'Debug') { 'native-debug' } else { 'native-release' }

if (-not $SkipBuild) {
    & (Join-Path $PSScriptRoot 'build.ps1') -Configuration $Configuration
}

Push-Location $repositoryRoot
try {
    $ctest = Join-Path (Split-Path -Parent $cmake) 'ctest.exe'
    Write-Host 'Running C/C++ tests...' -ForegroundColor Cyan
    Invoke-EzDeskCommand -FilePath $ctest -Arguments @('--preset', $nativePreset)

    Write-Host 'Running the managed/native ABI smoke test...' -ForegroundColor Cyan
    $managedSmokeTest = ".\tests\managed\EzDesk.Managed.SmokeTests\bin\$Configuration\net10.0-windows\EzDesk.Managed.SmokeTests.dll"
    Invoke-EzDeskCommand -FilePath $dotnet -Arguments @($managedSmokeTest)

    Write-Host 'Running the Agent Service/Session IPC tests...' -ForegroundColor Cyan
    $agentTests = ".\tests\managed\EzDesk.Agent.Core.Tests\bin\$Configuration\net10.0-windows\EzDesk.Agent.Core.Tests.dll"
    Invoke-EzDeskCommand -FilePath $dotnet -Arguments @($agentTests)

    Write-Host 'Running the control-plane process smoke test...' -ForegroundColor Cyan
    & (Join-Path $PSScriptRoot 'test-control-plane.ps1') -Configuration $Configuration
}
finally {
    Pop-Location
}

Write-Host "All EzDesk $Configuration tests passed." -ForegroundColor Green
