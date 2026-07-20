param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',

    [string]$LogPath
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'common.ps1')
Set-EzDeskDotNetEnvironment

$repositoryRoot = Get-EzDeskRepositoryRoot
$cmake = Get-EzDeskCMake
$ctest = Join-Path (Split-Path -Parent $cmake) 'ctest.exe'
$dotnet = Get-EzDeskDotNet
$preset = if ($Configuration -eq 'Debug') { 'native-debug' } else { 'native-release' }
if ([string]::IsNullOrWhiteSpace($LogPath)) {
    $timestamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $LogPath = Join-Path $repositoryRoot "artifacts\logs\m7-collaboration-$Configuration-$timestamp.log"
}
$resolvedLogPath = [System.IO.Path]::GetFullPath($LogPath)
[System.IO.Directory]::CreateDirectory((Split-Path -Parent $resolvedLogPath)) | Out-Null

$agentTests = Join-Path $repositoryRoot "tests\managed\EzDesk.Agent.Core.Tests\bin\$Configuration\net10.0-windows\EzDesk.Agent.Core.Tests.dll"
if (-not (Test-Path -LiteralPath $agentTests)) {
    & (Join-Path $PSScriptRoot 'build.ps1') -Configuration $Configuration
}

Start-Transcript -LiteralPath $resolvedLogPath -Force | Out-Null
try {
    Push-Location $repositoryRoot
    try {
        Write-Host 'Running M7 native display, ABR, audio and WebRTC gates...' -ForegroundColor Cyan
        Invoke-EzDeskCommand -FilePath $ctest -Arguments @(
            '--preset', $preset, '-R',
            'ezdesk_display_selector_tests|ezdesk_transport_tests|ezdesk_audio_tests|ezdesk_audio_probe|ezdesk_webrtc_probe',
            '--output-on-failure')
        Write-Host 'Running M7 clipboard and resumable-file gates...' -ForegroundColor Cyan
        Invoke-EzDeskCommand -FilePath $dotnet -Arguments @($agentTests)
        Write-Output '{"stage":"M7","status":"passed","display":true,"abr":true,"opus":true,"wasapi":true,"clipboard":true,"fileResume":true,"dataChannel":true}'
    }
    finally {
        Pop-Location
    }
}
finally {
    Stop-Transcript | Out-Null
}

Write-Host "M7 collaboration probe passed; log: $resolvedLogPath" -ForegroundColor Green
