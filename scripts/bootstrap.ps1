param(
    [switch]$ForceDotNetInstall
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'common.ps1')

$repositoryRoot = Get-EzDeskRepositoryRoot
$globalJson = Get-Content -Raw (Join-Path $repositoryRoot 'global.json') | ConvertFrom-Json
$requiredDotNetVersion = $globalJson.sdk.version
$localDotNetRoot = Join-Path $repositoryRoot '.tools\dotnet'
$localDotNet = Join-Path $localDotNetRoot 'dotnet.exe'

function Install-PinnedGitDependency {
    param(
        [Parameter(Mandatory = $true)][string]$Name,
        [Parameter(Mandatory = $true)][string]$Url,
        [Parameter(Mandatory = $true)][string]$Tag,
        [Parameter(Mandatory = $true)][string]$Commit,
        [Parameter(Mandatory = $true)][string]$Destination
    )

    $git = (Get-Command git -ErrorAction Stop).Source
    if (-not (Test-Path -LiteralPath $Destination)) {
        Invoke-EzDeskCommand -FilePath $git -Arguments @(
            'clone', '--branch', $Tag, '--depth', '1', '--recurse-submodules', '--shallow-submodules',
            $Url, $Destination
        )
    }

    $actualCommit = (& $git -C $Destination rev-parse HEAD).Trim()
    if ($LASTEXITCODE -ne 0 -or $actualCommit -ne $Commit) {
        throw "$Name source is not the pinned commit $Commit. Remove '$Destination' and run bootstrap.cmd again."
    }
}

if ($ForceDotNetInstall -or -not (Test-Path -LiteralPath $localDotNet)) {
    $toolsDirectory = Join-Path $repositoryRoot '.tools'
    $installScript = Join-Path $toolsDirectory 'dotnet-install.ps1'
    New-Item -ItemType Directory -Force -Path $toolsDirectory | Out-Null

    Write-Host "Installing .NET SDK $requiredDotNetVersion into the repository-local tool directory..."
    Invoke-WebRequest -UseBasicParsing -Uri 'https://dot.net/v1/dotnet-install.ps1' -OutFile $installScript
    & powershell -NoProfile -ExecutionPolicy Bypass -File $installScript -Version $requiredDotNetVersion -InstallDir $localDotNetRoot
    if ($LASTEXITCODE -ne 0) {
        throw ".NET SDK $requiredDotNetVersion installation failed."
    }
}

Install-PinnedGitDependency `
    -Name 'Mbed TLS' `
    -Url 'https://github.com/Mbed-TLS/mbedtls.git' `
    -Tag 'mbedtls-3.6.6' `
    -Commit '0bebf8b8c7f07abe3571ded48a11aa907a1ffb20' `
    -Destination (Join-Path $repositoryRoot '.tools\mbedtls-src')

Install-PinnedGitDependency `
    -Name 'libdatachannel' `
    -Url 'https://github.com/paullouisageneau/libdatachannel.git' `
    -Tag 'v0.24.3' `
    -Commit 'c6696d157b5612df2a741d9a03b192b47ab6cefb' `
    -Destination (Join-Path $repositoryRoot '.tools\libdatachannel-src')

Install-PinnedGitDependency `
    -Name 'Opus' `
    -Url 'https://github.com/xiph/opus.git' `
    -Tag 'v1.6' `
    -Commit 'a8b13e40d751c7b40833b94fc9437c5c3439da89' `
    -Destination (Join-Path $repositoryRoot '.tools\opus-src')

$dotnet = Get-EzDeskDotNet
$cmake = Get-EzDeskCMake

Push-Location $repositoryRoot
try {
    Write-Host 'Restoring repository-local .NET tools...'
    Invoke-EzDeskCommand -FilePath $dotnet -Arguments @('tool', 'restore')
}
finally {
    Pop-Location
}

Write-Host ''
Write-Host 'EzDesk toolchain is ready:' -ForegroundColor Green
Write-Host "  Repository: $repositoryRoot"
Write-Host "  .NET SDK:   $(& $dotnet --version) ($dotnet)"
Write-Host "  CMake:      $((& $cmake --version | Select-Object -First 1))"

$dockerCommand = Get-Command docker -ErrorAction SilentlyContinue
if ($null -eq $dockerCommand) {
    Write-Warning 'Docker was not found. M0 does not require it; M5 and later will.'
}
else {
    Write-Host "  Docker:     $(& $dockerCommand.Source --version)"
}
