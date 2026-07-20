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
    $LogPath = Join-Path $repositoryRoot "artifacts\logs\m5-control-plane-$Configuration-$timestamp.log"
}
$resolvedLogPath = [System.IO.Path]::GetFullPath($LogPath)
[System.IO.Directory]::CreateDirectory((Split-Path -Parent $resolvedLogPath)) | Out-Null
$composeFile = Join-Path $repositoryRoot 'deploy\compose.dev.yml'
$environmentFile = Join-Path $repositoryRoot '.env.example'
$docker = (Get-Command docker -ErrorAction Stop).Source

Start-Transcript -LiteralPath $resolvedLogPath -Force | Out-Null
try {
    Write-Host 'Starting PostgreSQL and Coturn acceptance services...' -ForegroundColor Cyan
    Invoke-EzDeskCommand -FilePath $docker -Arguments @(
        'compose', '--env-file', $environmentFile, '-f', $composeFile, 'up', '-d', 'postgres', 'coturn')

    Write-Host 'Running PostgreSQL-backed identity/session/WSS probe...' -ForegroundColor Cyan
    & (Join-Path $PSScriptRoot 'test-control-plane.ps1') `
        -Configuration $Configuration -StorageProvider PostgreSql

    Write-Host 'Running authenticated Coturn allocation and relay probe...' -ForegroundColor Cyan
    $turnOutput = & $docker run --rm --network ezdesk-dev_default --entrypoint turnutils_uclient `
        coturn/coturn:4.14.0-r0 -W replace-with-at-least-32-random-characters `
        -y -c -n 5 -p 3478 coturn 2>&1
    $turnOutput | Write-Output
    if ($LASTEXITCODE -ne 0 -or ($turnOutput -join "`n") -notmatch 'Total lost packets 0 \(0\.000000%\)') {
        throw 'Coturn relay probe did not deliver all packets.'
    }

    Write-Host 'Running native WebRTC over an authenticated TURN relay...' -ForegroundColor Cyan
    & (Join-Path $PSScriptRoot 'probe-turn-webrtc.ps1') -Configuration $Configuration
    if ($LASTEXITCODE -ne 0) {
        throw 'Native WebRTC TURN relay probe failed.'
    }

    Write-Host 'Reading the migrated PostgreSQL schema...' -ForegroundColor Cyan
    $tables = & $docker compose --env-file $environmentFile -f $composeFile exec -T postgres `
        psql -U ezdesk_dev -d ezdesk -At `
        '--command=SELECT table_name FROM information_schema.tables WHERE table_schema = current_schema() ORDER BY table_name;'
    if ($LASTEXITCODE -ne 0 -or $tables -notcontains '__EFMigrationsHistory' -or
        $tables -notcontains 'Devices' -or $tables -notcontains 'RemoteSessions') {
        throw 'PostgreSQL migration tables were not found.'
    }
    $tables | Write-Output
    Write-Output '{"stage":"M5","status":"passed","postgresMigration":true,"deviceProof":true,"wss":true,"turnRelayLoss":0,"nativeWebRtcRelay":true}'
}
finally {
    Stop-Transcript | Out-Null
}
Write-Host "M5 control-plane probe passed; log: $resolvedLogPath" -ForegroundColor Green
