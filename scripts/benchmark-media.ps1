param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',

    [uint32]$Display = 0,

    [uint32]$Seconds = 10,

    [uint32]$TimeoutMs = 100,

    [uint32]$BitRate = 8000000,

    [string]$LogPath
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'common.ps1')

$repositoryRoot = Get-EzDeskRepositoryRoot
$benchmark = Join-Path $repositoryRoot "artifacts\native\$Configuration\ezdesk_media_benchmark.exe"
if (-not (Test-Path -LiteralPath $benchmark)) {
    & (Join-Path $PSScriptRoot 'build.ps1') -Configuration $Configuration
}

if ([string]::IsNullOrWhiteSpace($LogPath)) {
    $timestamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $LogPath = Join-Path $repositoryRoot "artifacts\logs\m9-media-benchmark-$Configuration-$timestamp.log"
}
$resolvedLogPath = [System.IO.Path]::GetFullPath($LogPath)
[System.IO.Directory]::CreateDirectory((Split-Path -Parent $resolvedLogPath)) | Out-Null
& $benchmark --display $Display --seconds $Seconds --timeout-ms $TimeoutMs --bit-rate $BitRate 2>&1 |
    Tee-Object -FilePath $resolvedLogPath
if ($LASTEXITCODE -eq 2) { throw 'Adapter-matched hardware encoder is unavailable; benchmark was not downgraded.' }
if ($LASTEXITCODE -ne 0) { throw "Media benchmark failed with exit code $LASTEXITCODE." }
Write-Host "Media benchmark passed; log: $resolvedLogPath" -ForegroundColor Green
