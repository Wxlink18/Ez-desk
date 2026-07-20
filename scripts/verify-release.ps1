param(
    [Parameter(Mandatory = $true)]
    [string]$ReleaseDirectory
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$root = [System.IO.Path]::GetFullPath($ReleaseDirectory)
$manifestPath = Join-Path $root 'release-manifest.json'
$sumsPath = Join-Path $root 'SHA256SUMS'
$sbomPath = Join-Path $root 'sbom.spdx.json'
foreach ($required in @($manifestPath, $sumsPath, $sbomPath,
    (Join-Path $root 'agent\EzDesk.Agent.Service.exe'),
    (Join-Path $root 'agent\EzDesk.Agent.Session.exe'),
    (Join-Path $root 'controller\EzDesk.Controller.exe'),
    (Join-Path $root 'controller\ezdesk_native.dll'),
    (Join-Path $root 'control-plane\EzDesk.ControlPlane.dll'),
    (Join-Path $root 'LICENSE'),
    (Join-Path $root 'THIRD-PARTY-NOTICES.md'))) {
    if (-not (Test-Path -LiteralPath $required -PathType Leaf)) { throw "Release artifact is missing: $required" }
}

$manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
if ($manifest.product -ne 'EzDesk' -or $manifest.platform -ne 'win-x64' -or
    $manifest.version -notmatch '^\d+\.\d+\.\d+$') { throw 'Release manifest identity is invalid.' }
$seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
foreach ($entry in $manifest.files) {
    if ([string]::IsNullOrWhiteSpace($entry.path) -or $entry.path.Contains('..') -or
        -not $seen.Add([string]$entry.path)) { throw "Unsafe or duplicate manifest path: $($entry.path)" }
    $fullPath = [System.IO.Path]::GetFullPath((Join-Path $root ([string]$entry.path).Replace('/', '\')))
    if (-not $fullPath.StartsWith($root + [System.IO.Path]::DirectorySeparatorChar,
            [StringComparison]::OrdinalIgnoreCase) -or -not (Test-Path -LiteralPath $fullPath -PathType Leaf)) {
        throw "Manifest path escapes or is missing: $($entry.path)"
    }
    $file = Get-Item -LiteralPath $fullPath
    $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $fullPath).Hash.ToLowerInvariant()
    if ($file.Length -ne [long]$entry.bytes -or $hash -ne [string]$entry.sha256) {
        throw "Release hash or length mismatch: $($entry.path)"
    }
}
$unlisted = Get-ChildItem -LiteralPath $root -Recurse -File | Where-Object {
    $_.Name -notin @('release-manifest.json', 'SHA256SUMS') -and
    -not $seen.Contains($_.FullName.Substring($root.Length).TrimStart('\', '/').Replace('\', '/'))
}
if ($unlisted) { throw "Release contains unlisted files: $($unlisted.FullName -join ', ')" }

$sumLines = Get-Content -LiteralPath $sumsPath
if ($sumLines.Count -ne $manifest.files.Count) { throw 'SHA256SUMS entry count differs from the JSON manifest.' }
$sbom = Get-Content -LiteralPath $sbomPath -Raw | ConvertFrom-Json
if ($sbom.spdxVersion -ne 'SPDX-2.3' -or $sbom.packages.Count -lt 7) { throw 'SPDX SBOM is incomplete.' }

if ($manifest.signed) {
    foreach ($binary in Get-ChildItem -LiteralPath $root -Recurse -File |
        Where-Object { $_.Extension -in @('.exe', '.dll') }) {
        if ((Get-AuthenticodeSignature -LiteralPath $binary.FullName).Status -ne 'Valid') {
            throw "Signed release contains an invalid Authenticode binary: $($binary.FullName)"
        }
    }
}
Write-Host "Release verification passed: version=$($manifest.version) files=$($manifest.files.Count) signed=$($manifest.signed)" -ForegroundColor Green
