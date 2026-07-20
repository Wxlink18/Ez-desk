param(
    [ValidateSet('Release')]
    [string]$Configuration = 'Release',

    [uint32]$BenchmarkSeconds = 5,

    [string]$LogPath
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'common.ps1')
$repositoryRoot = Get-EzDeskRepositoryRoot
$cmakeText = Get-Content -LiteralPath (Join-Path $repositoryRoot 'CMakeLists.txt') -Raw
if ($cmakeText -notmatch 'project\(\s*EzDesk\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)') {
    throw 'Unable to read the product version.'
}
$version = $Matches[1]
$releaseDirectory = Join-Path $repositoryRoot "artifacts\release\ezdesk-$version-win-x64"
if ([string]::IsNullOrWhiteSpace($LogPath)) {
    $timestamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $LogPath = Join-Path $repositoryRoot "artifacts\logs\m9-release-$Configuration-$timestamp.log"
}
$resolvedLogPath = [System.IO.Path]::GetFullPath($LogPath)
[System.IO.Directory]::CreateDirectory((Split-Path -Parent $resolvedLogPath)) | Out-Null

Start-Transcript -LiteralPath $resolvedLogPath -Force | Out-Null
try {
    if (-not (Test-Path -LiteralPath $releaseDirectory)) {
        & (Join-Path $PSScriptRoot 'publish-release.ps1') -Configuration $Configuration
    }
    & (Join-Path $PSScriptRoot 'verify-release.ps1') -ReleaseDirectory $releaseDirectory
    & (Join-Path $PSScriptRoot 'test-control-plane.ps1') -Configuration $Configuration `
        -StorageProvider PostgreSql -ServerDll (Join-Path $releaseDirectory 'control-plane\EzDesk.ControlPlane.dll')
    & (Join-Path $PSScriptRoot 'benchmark-capture.ps1') -Configuration $Configuration -Seconds $BenchmarkSeconds
    & (Join-Path $PSScriptRoot 'benchmark-media.ps1') -Configuration $Configuration -Seconds $BenchmarkSeconds
    Write-Output "{`"stage`":`"M9`",`"status`":`"passed`",`"version`":`"$version`",`"manifest`":true,`"sbom`":true,`"packagedServer`":true,`"benchmarks`":true}"
}
finally {
    Stop-Transcript | Out-Null
}
Write-Host "M9 release probe passed; log: $resolvedLogPath" -ForegroundColor Green
