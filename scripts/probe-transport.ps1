param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'common.ps1')

$repositoryRoot = Get-EzDeskRepositoryRoot
$probe = Join-Path $repositoryRoot "artifacts\native\$Configuration\ezdesk_transport_probe.exe"
if (-not (Test-Path -LiteralPath $probe)) {
    & (Join-Path $PSScriptRoot 'build.ps1') -Configuration $Configuration
}

& $probe
exit $LASTEXITCODE

