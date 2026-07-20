param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',

    [uint32]$Display = 0,

    [uint32]$Seconds = 10,

    [uint32]$TimeoutMs = 100,

    [string]$LogPath
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'common.ps1')

$repositoryRoot = Get-EzDeskRepositoryRoot
$benchmark = Join-Path $repositoryRoot "artifacts\native\$Configuration\ezdesk_capture_benchmark.exe"
if (-not (Test-Path -LiteralPath $benchmark)) {
    & (Join-Path $PSScriptRoot 'build.ps1') -Configuration $Configuration
}

if ([string]::IsNullOrWhiteSpace($LogPath)) {
    $timestamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $LogPath = Join-Path $repositoryRoot "artifacts\logs\m9-capture-benchmark-$Configuration-$timestamp.log"
}
$resolvedLogPath = [System.IO.Path]::GetFullPath($LogPath)
[System.IO.Directory]::CreateDirectory((Split-Path -Parent $resolvedLogPath)) | Out-Null
& $benchmark --display $Display --seconds $Seconds --timeout-ms $TimeoutMs 2>&1 |
    Tee-Object -FilePath $resolvedLogPath
if ($LASTEXITCODE -notin @(0, 2)) { throw "Capture benchmark failed with exit code $LASTEXITCODE." }
if ($LASTEXITCODE -eq 2) { throw 'Capture benchmark produced no frames on this desktop.' }
Write-Host "Capture benchmark passed; log: $resolvedLogPath" -ForegroundColor Green
