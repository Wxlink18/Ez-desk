param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Debug',

    [string]$Urls = 'http://127.0.0.1:5080'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'common.ps1')
Set-EzDeskDotNetEnvironment

$repositoryRoot = Get-EzDeskRepositoryRoot
$dotnet = Get-EzDeskDotNet
$serverDll = Join-Path $repositoryRoot "src\server\EzDesk.ControlPlane\bin\$Configuration\net10.0\EzDesk.ControlPlane.dll"

if (-not (Test-Path -LiteralPath $serverDll)) {
    & (Join-Path $PSScriptRoot 'build.ps1') -Configuration $Configuration
}

& $dotnet $serverDll --urls $Urls

