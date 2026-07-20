param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',

    [string]$LogPath
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'common.ps1')

$repositoryRoot = Get-EzDeskRepositoryRoot
$probe = Join-Path $repositoryRoot "artifacts\native\$Configuration\ezdesk_webrtc_probe.exe"
if (-not (Test-Path -LiteralPath $probe)) {
    & (Join-Path $PSScriptRoot 'build.ps1') -Configuration $Configuration
}

if ([string]::IsNullOrWhiteSpace($LogPath)) {
    $timestamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $LogPath = Join-Path $repositoryRoot "artifacts\logs\m7-webrtc-p2p-$Configuration-$timestamp.log"
}
$resolvedLogPath = [System.IO.Path]::GetFullPath($LogPath)
[System.IO.Directory]::CreateDirectory((Split-Path -Parent $resolvedLogPath)) | Out-Null

& $probe 2>&1 | Tee-Object -FilePath $resolvedLogPath
if ($LASTEXITCODE -ne 0) {
    throw "Native WebRTC P2P probe failed with exit code $LASTEXITCODE. See $resolvedLogPath"
}
Write-Host "Native WebRTC P2P probe passed; log: $resolvedLogPath" -ForegroundColor Green
