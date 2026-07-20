param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',

    [uint32]$Display = 0
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'common.ps1')

$repositoryRoot = Get-EzDeskRepositoryRoot
$probe = Join-Path $repositoryRoot "artifacts\native\$Configuration\ezdesk_media_probe.exe"
if (-not (Test-Path -LiteralPath $probe)) {
    & (Join-Path $PSScriptRoot 'build.ps1') -Configuration $Configuration
}

& $probe --display $Display
exit $LASTEXITCODE
