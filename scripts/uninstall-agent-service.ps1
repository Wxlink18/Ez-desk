Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$principal = [Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Uninstalling the Windows Service requires an elevated PowerShell session.'
}

$serviceName = 'EzDeskAgent'
$service = Get-Service -Name $serviceName -ErrorAction SilentlyContinue
if ($null -eq $service) {
    Write-Host 'EzDeskAgent is not installed.'
    exit 0
}
if ($service.Status -ne 'Stopped') {
    Stop-Service -Name $serviceName -Force
    $service.WaitForStatus('Stopped', [TimeSpan]::FromSeconds(20))
}
& sc.exe delete $serviceName | Write-Output
if ($LASTEXITCODE -ne 0) { throw 'Unable to delete EzDeskAgent.' }
Write-Host 'EzDeskAgent was removed. The published package was not deleted.' -ForegroundColor Green
