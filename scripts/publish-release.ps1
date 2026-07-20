param(
    [ValidateSet('Release')]
    [string]$Configuration = 'Release',

    [string]$OutputDirectory,

    [string]$CodeSigningCertificateThumbprint,

    [switch]$Force
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'common.ps1')
Set-EzDeskDotNetEnvironment

$repositoryRoot = Get-EzDeskRepositoryRoot
$dotnet = Get-EzDeskDotNet
$cmakeText = Get-Content -LiteralPath (Join-Path $repositoryRoot 'CMakeLists.txt') -Raw
if ($cmakeText -notmatch 'project\(\s*EzDesk\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)') {
    throw 'Unable to read the product version from the root CMake project.'
}
$version = $Matches[1]
if ([string]::IsNullOrWhiteSpace($OutputDirectory)) {
    $OutputDirectory = Join-Path $repositoryRoot "artifacts\release\ezdesk-$version-win-x64"
}
$artifactRoot = [System.IO.Path]::GetFullPath((Join-Path $repositoryRoot 'artifacts\release'))
$resolvedOutput = [System.IO.Path]::GetFullPath($OutputDirectory)
if (-not $resolvedOutput.StartsWith($artifactRoot + [System.IO.Path]::DirectorySeparatorChar,
        [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Release output must be a child of artifacts\release.'
}
if (Test-Path -LiteralPath $resolvedOutput) {
    if (-not $Force) { throw "Release output already exists: $resolvedOutput. Pass -Force to rebuild it." }
    Remove-Item -Recurse -Force -LiteralPath $resolvedOutput
}
[System.IO.Directory]::CreateDirectory($resolvedOutput) | Out-Null

$agent = Join-Path $resolvedOutput 'agent'
$controller = Join-Path $resolvedOutput 'controller'
$server = Join-Path $resolvedOutput 'control-plane'
foreach ($directory in @($agent, $controller, $server)) {
    [System.IO.Directory]::CreateDirectory($directory) | Out-Null
}

foreach ($project in @(
    'src\managed\EzDesk.Agent.Service\EzDesk.Agent.Service.csproj',
    'src\managed\EzDesk.Agent.Session\EzDesk.Agent.Session.csproj')) {
    Invoke-EzDeskCommand -FilePath $dotnet -Arguments @(
        'publish', (Join-Path $repositoryRoot $project), '-c', $Configuration,
        '-r', 'win-x64', '--self-contained', 'false', '--nologo', '-o', $agent)
}
Invoke-EzDeskCommand -FilePath $dotnet -Arguments @(
    'publish', (Join-Path $repositoryRoot 'src\managed\EzDesk.Controller\EzDesk.Controller.csproj'),
    '-c', $Configuration, '-r', 'win-x64', '--self-contained', 'false', '--nologo', '-o', $controller)
Invoke-EzDeskCommand -FilePath $dotnet -Arguments @(
    'publish', (Join-Path $repositoryRoot 'src\server\EzDesk.ControlPlane\EzDesk.ControlPlane.csproj'),
    '-c', $Configuration, '--self-contained', 'false', '--no-restore', '--nologo', '-o', $server)

$nativeDll = Join-Path $repositoryRoot "artifacts\native\$Configuration\ezdesk_native.dll"
if (-not (Test-Path -LiteralPath $nativeDll)) { throw 'Release native runtime is missing; run build.cmd first.' }
Copy-Item -LiteralPath $nativeDll -Destination $controller -Force
Copy-Item -LiteralPath (Join-Path $repositoryRoot 'scripts\install-agent-service.ps1') -Destination $agent
Copy-Item -LiteralPath (Join-Path $repositoryRoot 'scripts\uninstall-agent-service.ps1') -Destination $agent
foreach ($file in @('README.md', 'THIRD-PARTY-NOTICES.md', 'LICENSE')) {
    Copy-Item -LiteralPath (Join-Path $repositoryRoot $file) -Destination $resolvedOutput
}
Copy-Item -LiteralPath (Join-Path $repositoryRoot 'deploy') -Destination $resolvedOutput -Recurse
Copy-Item -LiteralPath (Join-Path $repositoryRoot 'docs') -Destination $resolvedOutput -Recurse
$licenseDirectory = Join-Path $resolvedOutput 'licenses\third-party'
[System.IO.Directory]::CreateDirectory($licenseDirectory) | Out-Null
$thirdPartyLicenses = [ordered]@{
    'libdatachannel-LICENSE.txt' = '.tools\libdatachannel-src\LICENSE'
    'mbedtls-LICENSE.txt' = '.tools\mbedtls-src\LICENSE'
    'opus-COPYING.txt' = '.tools\opus-src\COPYING'
    'opus-LICENSE-PLEASE-READ.txt' = '.tools\opus-src\LICENSE_PLEASE_READ.txt'
    'libjuice-LICENSE.txt' = '.tools\libdatachannel-src\deps\libjuice\LICENSE'
    'libsrtp-LICENSE.txt' = '.tools\libdatachannel-src\deps\libsrtp\LICENSE'
    'usrsctp-LICENSE.txt' = '.tools\libdatachannel-src\deps\usrsctp\LICENSE.md'
    'nlohmann-json-LICENSE.txt' = '.tools\libdatachannel-src\deps\json\LICENSE.MIT'
    'plog-LICENSE.txt' = '.tools\libdatachannel-src\deps\plog\LICENSE'
}
foreach ($entry in $thirdPartyLicenses.GetEnumerator()) {
    $source = Join-Path $repositoryRoot $entry.Value
    if (-not (Test-Path -LiteralPath $source -PathType Leaf)) { throw "Third-party license is missing: $source" }
    Copy-Item -LiteralPath $source -Destination (Join-Path $licenseDirectory $entry.Key)
}

$forbidden = Get-ChildItem -LiteralPath $resolvedOutput -Recurse -File | Where-Object {
    $_.Name -eq '.env' -or $_.Extension -in @('.pfx', '.pem', '.key')
}
if ($forbidden) { throw "Release contains forbidden secret material: $($forbidden.FullName -join ', ')" }

if (-not [string]::IsNullOrWhiteSpace($CodeSigningCertificateThumbprint)) {
    $signTool = (Get-Command signtool.exe -ErrorAction Stop).Source
    foreach ($binary in Get-ChildItem -LiteralPath $resolvedOutput -Recurse -File |
        Where-Object { $_.Extension -in @('.exe', '.dll') }) {
        Invoke-EzDeskCommand -FilePath $signTool -Arguments @(
            'sign', '/sha1', $CodeSigningCertificateThumbprint, '/fd', 'SHA256',
            '/tr', 'http://timestamp.digicert.com', '/td', 'SHA256', $binary.FullName)
    }
}

$sbom = [ordered]@{
    spdxVersion = 'SPDX-2.3'
    dataLicense = 'CC0-1.0'
    SPDXID = 'SPDXRef-DOCUMENT'
    name = "EzDesk-$version"
    documentNamespace = "https://ezdesk.local/spdx/$version/$([Guid]::NewGuid())"
    creationInfo = @{ created = [DateTimeOffset]::UtcNow.ToString('o'); creators = @('Tool: EzDesk publish-release.ps1') }
    packages = @(
        @{ name='EzDesk'; versionInfo=$version; SPDXID='SPDXRef-Package-EzDesk'; licenseConcluded='Apache-2.0' },
        @{ name='libdatachannel'; versionInfo='0.24.3'; SPDXID='SPDXRef-Package-libdatachannel'; licenseConcluded='MPL-2.0' },
        @{ name='Mbed-TLS'; versionInfo='3.6.6'; SPDXID='SPDXRef-Package-MbedTLS'; licenseConcluded='Apache-2.0' },
        @{ name='Opus'; versionInfo='1.6'; SPDXID='SPDXRef-Package-Opus'; licenseConcluded='BSD-3-Clause' },
        @{ name='Entity-Framework-Core'; versionInfo='10.0.10'; SPDXID='SPDXRef-Package-EFCore'; licenseConcluded='MIT' },
        @{ name='Npgsql'; versionInfo='10.0.3'; SPDXID='SPDXRef-Package-Npgsql'; licenseConcluded='PostgreSQL' },
        @{ name='Coturn'; versionInfo='4.14.0-r0'; SPDXID='SPDXRef-Package-Coturn'; licenseConcluded='BSD-3-Clause' }
    )
}
$sbom | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $resolvedOutput 'sbom.spdx.json') -Encoding utf8

$files = Get-ChildItem -LiteralPath $resolvedOutput -Recurse -File |
    Where-Object { $_.Name -notin @('SHA256SUMS', 'release-manifest.json') } |
    Sort-Object FullName
$manifestFiles = foreach ($file in $files) {
    $relative = $file.FullName.Substring($resolvedOutput.Length).TrimStart('\', '/').Replace('\', '/')
    $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $file.FullName).Hash.ToLowerInvariant()
    [ordered]@{ path = $relative; bytes = $file.Length; sha256 = $hash }
}
$manifest = [ordered]@{
    product = 'EzDesk'; version = $version; platform = 'win-x64'; configuration = $Configuration
    createdAtUtc = [DateTimeOffset]::UtcNow.ToString('o')
    signed = -not [string]::IsNullOrWhiteSpace($CodeSigningCertificateThumbprint)
    files = @($manifestFiles)
}
$manifest | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $resolvedOutput 'release-manifest.json') -Encoding utf8
($manifestFiles | ForEach-Object { "$($_.sha256)  $($_.path)" }) |
    Set-Content -LiteralPath (Join-Path $resolvedOutput 'SHA256SUMS') -Encoding ascii

$zipPath = "$resolvedOutput.zip"
if (Test-Path -LiteralPath $zipPath) { Remove-Item -LiteralPath $zipPath -Force }
Compress-Archive -Path (Join-Path $resolvedOutput '*') -DestinationPath $zipPath -CompressionLevel Optimal
Write-Host "EzDesk $version release published: $resolvedOutput" -ForegroundColor Green
Write-Host "Archive: $zipPath" -ForegroundColor Green
