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
$dotnet = Get-EzDeskDotNet
if ([string]::IsNullOrWhiteSpace($LogPath)) {
    $timestamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $LogPath = Join-Path $repositoryRoot "artifacts\logs\m6-agent-$Configuration-$timestamp.log"
}
$resolvedLogPath = [System.IO.Path]::GetFullPath($LogPath)
[System.IO.Directory]::CreateDirectory((Split-Path -Parent $resolvedLogPath)) | Out-Null

$testDll = Join-Path $repositoryRoot "tests\managed\EzDesk.Agent.Core.Tests\bin\$Configuration\net10.0-windows\EzDesk.Agent.Core.Tests.dll"
$serviceDll = Join-Path $repositoryRoot "src\managed\EzDesk.Agent.Service\bin\$Configuration\net10.0-windows\EzDesk.Agent.Service.dll"
if (-not (Test-Path -LiteralPath $testDll) -or -not (Test-Path -LiteralPath $serviceDll)) {
    & (Join-Path $PSScriptRoot 'build.ps1') -Configuration $Configuration
}

Start-Transcript -LiteralPath $resolvedLogPath -Force | Out-Null
try {
    Write-Host 'Running cross-process Agent IPC and policy tests...' -ForegroundColor Cyan
    Invoke-EzDeskCommand -FilePath $dotnet -Arguments @($testDll)

    Write-Host 'Starting the Windows Service host in safe console mode...' -ForegroundColor Cyan
    $stdout = Join-Path $repositoryRoot 'artifacts\logs\m6-agent-service.stdout.log'
    $stderr = Join-Path $repositoryRoot 'artifacts\logs\m6-agent-service.stderr.log'
    $previousLaunchWorker = $env:Agent__LaunchWorker
    $env:Agent__LaunchWorker = 'false'
    try {
        $process = Start-Process -FilePath $dotnet -ArgumentList @($serviceDll) `
            -WorkingDirectory (Split-Path -Parent $serviceDll) -PassThru -WindowStyle Hidden `
            -RedirectStandardOutput $stdout -RedirectStandardError $stderr
        Start-Sleep -Seconds 2
        if ($process.HasExited) {
            throw "Agent Service host exited early with code $($process.ExitCode)."
        }
        Stop-Process -Id $process.Id
        $process.WaitForExit()
    }
    finally {
        $env:Agent__LaunchWorker = $previousLaunchWorker
    }
    Get-Content -LiteralPath $stdout | Write-Output
    Get-Content -LiteralPath $stderr | Write-Output
    Write-Output '{"stage":"M6","status":"passed","ipc":"cross-process","peerIdentity":true,"policy":"default-deny","restart":"bounded","serviceHost":true}'
}
finally {
    Stop-Transcript | Out-Null
}

Write-Host "M6 Agent probe passed; log: $resolvedLogPath" -ForegroundColor Green
