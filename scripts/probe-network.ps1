param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',

    [string]$LogPath
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'common.ps1')
$repositoryRoot = Get-EzDeskRepositoryRoot
$probe = Join-Path $repositoryRoot "artifacts\native\$Configuration\ezdesk_network_probe.exe"
if (-not (Test-Path -LiteralPath $probe)) {
    throw "Network probe not found: $probe. Run build.cmd -Configuration $Configuration first."
}

if ([string]::IsNullOrWhiteSpace($LogPath)) {
    $timestamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $LogPath = Join-Path $repositoryRoot "artifacts\logs\m3-network-$Configuration-$timestamp.log"
}
$resolvedLogPath = [System.IO.Path]::GetFullPath($LogPath)
$logDirectory = Split-Path -Parent $resolvedLogPath
[System.IO.Directory]::CreateDirectory($logDirectory) | Out-Null

Write-Host "Running deterministic M3.4 network probe; log: $resolvedLogPath" -ForegroundColor Cyan
& $probe 2>&1 | Tee-Object -FilePath $resolvedLogPath
if ($LASTEXITCODE -ne 0) {
    throw "M3.4 network probe failed with exit code $LASTEXITCODE. See $resolvedLogPath"
}
Write-Host 'M3.4 network probe passed.' -ForegroundColor Green
