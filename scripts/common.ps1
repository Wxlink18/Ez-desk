Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$script:EzDeskRepositoryRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path

function Get-EzDeskRepositoryRoot {
    return $script:EzDeskRepositoryRoot
}

function Get-EzDeskDotNet {
    $repositoryRoot = Get-EzDeskRepositoryRoot
    $localDotNet = Join-Path $repositoryRoot '.tools\dotnet\dotnet.exe'
    if (Test-Path -LiteralPath $localDotNet) {
        return $localDotNet
    }

    $command = Get-Command dotnet -ErrorAction SilentlyContinue
    if ($null -eq $command) {
        throw 'The .NET SDK was not found. Run bootstrap.cmd first.'
    }

    $version = & $command.Source --version
    if ($LASTEXITCODE -ne 0 -or [version]$version -lt [version]'10.0.100') {
        throw "The .NET 10 SDK is required; current version: $version. Run bootstrap.cmd first."
    }

    return $command.Source
}

function Get-EzDeskCMake {
    $command = Get-Command cmake -ErrorAction SilentlyContinue
    if ($null -ne $command) {
        return $command.Source
    }

    $candidates = @(
        'C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe',
        'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe',
        'C:\Program Files\CMake\bin\cmake.exe'
    )

    foreach ($candidate in $candidates) {
        if (Test-Path -LiteralPath $candidate) {
            return $candidate
        }
    }

    $vsWhere = 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path -LiteralPath $vsWhere) {
        $found = & $vsWhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -find 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe' |
            Select-Object -First 1
        if (-not [string]::IsNullOrWhiteSpace($found) -and (Test-Path -LiteralPath $found)) {
            return $found
        }
    }

    throw 'CMake/MSVC was not found. Install the Visual Studio Desktop development with C++ workload.'
}

function Invoke-EzDeskCommand {
    param(
        [Parameter(Mandatory = $true)]
        [string]$FilePath,

        [Parameter(Mandatory = $true)]
        [string[]]$Arguments
    )

    & $FilePath @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "Command failed with exit code $LASTEXITCODE`: $FilePath $($Arguments -join ' ')"
    }
}

function Set-EzDeskDotNetEnvironment {
    $env:DOTNET_CLI_TELEMETRY_OPTOUT = '1'
    $env:DOTNET_SKIP_FIRST_TIME_EXPERIENCE = '1'
    $env:DOTNET_NOLOGO = '1'
}
