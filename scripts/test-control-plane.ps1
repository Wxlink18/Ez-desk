param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Debug',

    [ValidateSet('InMemory', 'PostgreSql')]
    [string]$StorageProvider = 'InMemory',

    [string]$ConnectionString = 'Host=127.0.0.1;Port=54329;Database=ezdesk;Username=ezdesk_dev;Password=change-this-local-password',

    [string]$ServerDll
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'common.ps1')
Set-EzDeskDotNetEnvironment

$repositoryRoot = Get-EzDeskRepositoryRoot
$dotnet = Get-EzDeskDotNet
if ([string]::IsNullOrWhiteSpace($ServerDll)) {
    $serverDll = Join-Path $repositoryRoot "src\server\EzDesk.ControlPlane\bin\$Configuration\net10.0\EzDesk.ControlPlane.dll"
} else {
    $serverDll = [System.IO.Path]::GetFullPath($ServerDll)
}
$integrationDll = Join-Path $repositoryRoot `
    "tests\managed\EzDesk.ControlPlane.IntegrationTests\bin\$Configuration\net10.0-windows\EzDesk.ControlPlane.IntegrationTests.dll"
foreach ($requiredArtifact in @($serverDll, $integrationDll)) {
    if (-not (Test-Path -LiteralPath $requiredArtifact)) {
        throw "Required control-plane test artifact not found: $requiredArtifact. Run build.cmd first."
    }
}

$listener = [System.Net.Sockets.TcpListener]::new([System.Net.IPAddress]::Loopback, 0)
$listener.Start()
$port = ([System.Net.IPEndPoint]$listener.LocalEndpoint).Port
$listener.Stop()
$baseUrl = "http://127.0.0.1:$port"

$startInfo = New-Object System.Diagnostics.ProcessStartInfo
$startInfo.FileName = $dotnet
$testSigningKey = 'm5-test-token-signing-key-32-bytes-minimum'
$testRegistrationPepper = 'm5-test-registration-pepper-32-bytes-minimum'
$testTurnSecret = 'm5-test-turn-shared-secret-32-bytes-minimum'
$testBootstrapKey = 'm5-test-bootstrap-admin-key-32-bytes-minimum'
$testAdminPepper = 'm8-test-admin-key-pepper-32-bytes-minimum'
$testAuditKey = 'm8-test-audit-signing-key-32-bytes-minimum'
$storageArguments = if ($StorageProvider -eq 'PostgreSql') {
    "--Storage:Provider=PostgreSql --Storage:ConnectionString=`"$ConnectionString`""
} else {
    '--Storage:Provider=InMemory'
}
$startInfo.Arguments = "`"$serverDll`" --urls `"$baseUrl`" --environment Development $storageArguments " +
    "--Security:TokenSigningKey=$testSigningKey " +
    "--Security:RegistrationPepper=$testRegistrationPepper --Security:TurnSharedSecret=$testTurnSecret " +
    "--Security:BootstrapAdminKey=$testBootstrapKey --Security:AdminApiKeyPepper=$testAdminPepper " +
    "--Security:AuditSigningKey=$testAuditKey"
$startInfo.UseShellExecute = $false
$startInfo.CreateNoWindow = $true
$startInfo.RedirectStandardOutput = $true
$startInfo.RedirectStandardError = $true

# Process avoids the duplicate Path/PATH key issue in Windows PowerShell 5.1 sandboxes.
$serverProcess = New-Object System.Diagnostics.Process
$serverProcess.StartInfo = $startInfo
if (-not $serverProcess.Start()) {
    throw 'The control-plane process could not be started.'
}

try {
    $started = $false
    for ($attempt = 0; $attempt -lt 40; $attempt++) {
        if ($serverProcess.HasExited) {
            $serverError = $serverProcess.StandardError.ReadToEnd()
            $serverOutput = $serverProcess.StandardOutput.ReadToEnd()
            throw "The control plane exited early with code $($serverProcess.ExitCode).`n$serverError`n$serverOutput"
        }
        try {
            $live = Invoke-RestMethod -Uri "$baseUrl/health/live" -TimeoutSec 1
            $started = $true
            break
        }
        catch {
            Start-Sleep -Milliseconds 200
        }
    }
    if (-not $started -or $live.status -ne 'Healthy') {
        throw 'The control plane did not become live in time.'
    }

    $ready = Invoke-RestMethod -Uri "$baseUrl/health/ready" -TimeoutSec 2
    if ($ready.status -ne 'Healthy') {
        throw "Unexpected readiness status: $($ready.status)"
    }

    $validCorrelationId = 'ezdesk-control-plane-smoke'
    $systemResponse = Invoke-WebRequest -UseBasicParsing -Uri "$baseUrl/api/v1/system/info" `
        -Headers @{ 'X-Correlation-ID' = $validCorrelationId } -TimeoutSec 2
    $systemInfo = $systemResponse.Content | ConvertFrom-Json
    if ($systemInfo.service -ne 'EzDesk.ControlPlane' -or $systemInfo.protocolVersion -ne 1) {
        throw 'The system information endpoint returned unexpected content.'
    }
    if ($systemResponse.Headers['X-Correlation-ID'] -ne $validCorrelationId) {
        throw 'A valid correlation ID was not preserved.'
    }

    $unsafeCorrelationId = 'x' * 80
    $sanitizedResponse = Invoke-WebRequest -UseBasicParsing -Uri "$baseUrl/api/v1/system/info" `
        -Headers @{ 'X-Correlation-ID' = $unsafeCorrelationId } -TimeoutSec 2
    if ($sanitizedResponse.Headers['X-Correlation-ID'] -eq $unsafeCorrelationId) {
        throw 'An oversized correlation ID was not replaced.'
    }

    Invoke-EzDeskCommand -FilePath $dotnet -Arguments @(
        $integrationDll, $baseUrl, $testBootstrapKey, $testTurnSecret)
    Write-Host 'Control plane smoke test passed: health, identity proof, one-time challenges, sessions, TURN, WSS replay protection.' -ForegroundColor Green
}
finally {
    if ($null -ne $serverProcess -and -not $serverProcess.HasExited) {
        $serverProcess.Kill()
        $serverProcess.WaitForExit()
    }
    $serverProcess.Dispose()
}
