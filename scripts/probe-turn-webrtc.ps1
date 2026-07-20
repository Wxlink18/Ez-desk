param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',

    [string]$TurnSharedSecret = 'replace-with-at-least-32-random-characters',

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

$composeFile = Join-Path $repositoryRoot 'deploy\compose.dev.yml'
$environmentFile = Join-Path $repositoryRoot '.env.example'
$docker = (Get-Command docker -ErrorAction Stop).Source

if ([string]::IsNullOrWhiteSpace($LogPath)) {
    $timestamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $LogPath = Join-Path $repositoryRoot "artifacts\logs\m7-webrtc-turn-$Configuration-$timestamp.log"
}
$resolvedLogPath = [System.IO.Path]::GetFullPath($LogPath)
[System.IO.Directory]::CreateDirectory((Split-Path -Parent $resolvedLogPath)) | Out-Null

Start-Transcript -LiteralPath $resolvedLogPath -Force | Out-Null
try {
Write-Host 'Starting the host-facing Coturn acceptance service...' -ForegroundColor Cyan
Invoke-EzDeskCommand -FilePath $docker -Arguments @(
    'compose', '--profile', 'acceptance', '--env-file', $environmentFile,
    '-f', $composeFile, 'up', '-d', 'coturn-host-probe')

# Coturn REST auth uses an expiry-bearing username and HMAC-SHA1 credential.
# HMAC-SHA1 is required for TURN interoperability; DTLS-SRTP still protects media.
$expiry = [DateTimeOffset]::UtcNow.AddMinutes(10).ToUnixTimeSeconds()
$username = ([string]$expiry) + ':native-probe'
$hmac = [System.Security.Cryptography.HMACSHA1]::new(
    [Text.Encoding]::UTF8.GetBytes($TurnSharedSecret))
try {
    $credential = [Convert]::ToBase64String(
        $hmac.ComputeHash([Text.Encoding]::UTF8.GetBytes($username)))
}
finally {
    $hmac.Dispose()
}

& $probe --turn-url 'turn:127.0.0.1:3479?transport=udp' `
    --turn-username $username --turn-credential $credential --relay-only
if ($LASTEXITCODE -ne 0) {
    throw "Native WebRTC TURN relay probe failed with exit code $LASTEXITCODE."
}
}
finally {
    Stop-Transcript | Out-Null
}

Write-Host "Native WebRTC TURN relay probe passed; log: $resolvedLogPath" -ForegroundColor Green
