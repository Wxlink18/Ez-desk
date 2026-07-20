param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',

    [string]$LogPath
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'common.ps1')

$repositoryRoot = Get-EzDeskRepositoryRoot
if ([string]::IsNullOrWhiteSpace($LogPath)) {
    $timestamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $LogPath = Join-Path $repositoryRoot "artifacts\logs\m8-administration-$Configuration-$timestamp.log"
}
$resolvedLogPath = [System.IO.Path]::GetFullPath($LogPath)
[System.IO.Directory]::CreateDirectory((Split-Path -Parent $resolvedLogPath)) | Out-Null
$docker = (Get-Command docker -ErrorAction Stop).Source

Start-Transcript -LiteralPath $resolvedLogPath -Force | Out-Null
try {
    Write-Host 'Starting the M8 PostgreSQL acceptance dependency...' -ForegroundColor Cyan
    Invoke-EzDeskCommand -FilePath $docker -Arguments @(
        'compose', '--env-file', (Join-Path $repositoryRoot '.env.example'),
        '-f', (Join-Path $repositoryRoot 'deploy\compose.dev.yml'), 'up', '-d', 'postgres')

    & (Join-Path $PSScriptRoot 'test-control-plane.ps1') `
        -Configuration $Configuration -StorageProvider PostgreSql
    Write-Output '{"stage":"M8","status":"passed","rbac":true,"operatorRevocation":true,"deviceRevocation":true,"auditIntegrity":true,"postgresMigration":true,"prometheus":true}'
}
finally {
    Stop-Transcript | Out-Null
}

Write-Host "M8 administration probe passed; log: $resolvedLogPath" -ForegroundColor Green
