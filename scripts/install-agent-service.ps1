param(
    [string]$PackageDirectory,
    [switch]$ReplaceExisting
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'common.ps1')

$repositoryRoot = Get-EzDeskRepositoryRoot
if ([string]::IsNullOrWhiteSpace($PackageDirectory)) {
    $PackageDirectory = Join-Path $repositoryRoot 'artifacts\package\agent'
}
$serviceExe = Join-Path ([System.IO.Path]::GetFullPath($PackageDirectory)) 'EzDesk.Agent.Service.exe'
if (-not (Test-Path -LiteralPath $serviceExe)) {
    throw 'Published Agent package was not found. Run publish-agent.cmd first.'
}

$principal = [Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Installing the Windows Service requires an elevated PowerShell session.'
}

$serviceName = 'EzDeskAgent'
$existing = Get-Service -Name $serviceName -ErrorAction SilentlyContinue
if ($null -ne $existing) {
    if (-not $ReplaceExisting) {
        throw 'EzDeskAgent already exists. Pass -ReplaceExisting to replace this exact service.'
    }
    if ($existing.Status -ne 'Stopped') {
        Stop-Service -Name $serviceName -Force
        $existing.WaitForStatus('Stopped', [TimeSpan]::FromSeconds(20))
    }
    & sc.exe delete $serviceName | Write-Output
    if ($LASTEXITCODE -ne 0) { throw 'Unable to delete the existing EzDeskAgent service.' }
}

& sc.exe create $serviceName "binPath= `"$serviceExe`"" 'start= auto' 'obj= LocalSystem' 'DisplayName= EzDesk Agent' | Write-Output
if ($LASTEXITCODE -ne 0) { throw 'Unable to create EzDeskAgent.' }
& sc.exe description $serviceName 'EzDesk privileged session broker; media and UI run in a visible user-session Worker.' | Write-Output
& sc.exe failure $serviceName 'reset= 86400' 'actions= restart/5000/restart/15000/restart/60000' | Write-Output
& sc.exe failureflag $serviceName 1 | Write-Output
Start-Service -Name $serviceName
(Get-Service -Name $serviceName).WaitForStatus('Running', [TimeSpan]::FromSeconds(20))
Write-Host 'EzDeskAgent is installed and running as LocalSystem.' -ForegroundColor Green
