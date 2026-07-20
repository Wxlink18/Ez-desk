param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Debug'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'common.ps1')
Set-EzDeskDotNetEnvironment

$repositoryRoot = Get-EzDeskRepositoryRoot
$cmake = Get-EzDeskCMake
$dotnet = Get-EzDeskDotNet
$nativePreset = if ($Configuration -eq 'Debug') { 'native-debug' } else { 'native-release' }

Push-Location $repositoryRoot
try {
    Write-Host 'Configuring the C++ projects...' -ForegroundColor Cyan
    Invoke-EzDeskCommand -FilePath $cmake -Arguments @('--preset', 'windows-msvc')

    Write-Host "Building the C++ projects ($Configuration)..." -ForegroundColor Cyan
    Invoke-EzDeskCommand -FilePath $cmake -Arguments @('--build', '--preset', $nativePreset)

    Write-Host "Restoring and building the .NET 10 projects ($Configuration)..." -ForegroundColor Cyan
    Invoke-EzDeskCommand -FilePath $dotnet -Arguments @('restore', '.\EzDesk.slnx', '--nologo')
    Invoke-EzDeskCommand -FilePath $dotnet -Arguments @(
        'build',
        '.\EzDesk.slnx',
        '-c',
        $Configuration,
        '--no-restore',
        '--nologo'
    )
}
finally {
    Pop-Location
}

Write-Host "EzDesk $Configuration build completed." -ForegroundColor Green
