param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',

    [string]$OutputDirectory
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'common.ps1')
Set-EzDeskDotNetEnvironment

$repositoryRoot = Get-EzDeskRepositoryRoot
$dotnet = Get-EzDeskDotNet
if ([string]::IsNullOrWhiteSpace($OutputDirectory)) {
    $OutputDirectory = Join-Path $repositoryRoot 'artifacts\package\agent'
}
$resolvedOutput = [System.IO.Path]::GetFullPath($OutputDirectory)
if (-not $resolvedOutput.StartsWith([System.IO.Path]::GetFullPath((Join-Path $repositoryRoot 'artifacts')), [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Agent publish output must stay under artifacts.'
}
[System.IO.Directory]::CreateDirectory($resolvedOutput) | Out-Null

foreach ($project in @(
    'src\managed\EzDesk.Agent.Service\EzDesk.Agent.Service.csproj',
    'src\managed\EzDesk.Agent.Session\EzDesk.Agent.Session.csproj')) {
    Invoke-EzDeskCommand -FilePath $dotnet -Arguments @(
        'publish', (Join-Path $repositoryRoot $project), '-c', $Configuration,
        '-r', 'win-x64', '--self-contained', 'false', '--nologo', '-o', $resolvedOutput)
}

Write-Host "Agent package published: $resolvedOutput" -ForegroundColor Green
