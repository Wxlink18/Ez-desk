param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Debug'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'common.ps1')

$repositoryRoot = Get-EzDeskRepositoryRoot
$controller = Join-Path $repositoryRoot "src\managed\EzDesk.Controller\bin\$Configuration\net10.0-windows\EzDesk.Controller.exe"

if (-not (Test-Path -LiteralPath $controller)) {
    & (Join-Path $PSScriptRoot 'build.ps1') -Configuration $Configuration
}

Start-Process -FilePath $controller

