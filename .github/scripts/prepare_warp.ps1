param(
    [Parameter(Mandatory = $true)]
    [string]$OutputDirectory,
    [string]$PackageDirectory = (Join-Path $PSScriptRoot '../../out/test_dependencies/warp_1.0.18')
)

$ErrorActionPreference = 'Stop'
$warpVersion = '1.0.18'
$expectedHash = '46b06af8ff6b52e62b05c81f0835351747e2dd8b65a54a040379f0d73edaf58645bf92f775682e52aba2e6283c34602f32fdf861f563f22053b2b39e0c5bc37f'
New-Item -ItemType Directory -Force -Path $PackageDirectory | Out-Null
$archive = Join-Path $PackageDirectory "warp.$warpVersion.zip"

# 固定版本與雜湊，避免執行環境更新後默默改用不同的軟體光柵器。
if (-not (Test-Path -LiteralPath $archive)) {
    Invoke-WebRequest -Uri "https://www.nuget.org/api/v2/package/Microsoft.Direct3D.WARP/$warpVersion" -OutFile $archive
}
if ((Get-FileHash -LiteralPath $archive -Algorithm SHA512).Hash -ne $expectedHash) {
    throw 'The downloaded WARP package does not match its pinned SHA512 hash.'
}
$expanded = Join-Path $PackageDirectory 'expanded'
Expand-Archive -LiteralPath $archive -DestinationPath $expanded -Force
New-Item -ItemType Directory -Force -Path $OutputDirectory | Out-Null
Copy-Item -LiteralPath (Join-Path $expanded 'build/native/bin/x64/d3d10warp.dll') -Destination $OutputDirectory
$licenseDirectory = Join-Path $OutputDirectory 'd3d12/warp'
New-Item -ItemType Directory -Force -Path $licenseDirectory | Out-Null
Copy-Item -LiteralPath (Join-Path $expanded 'LICENSE.TXT') -Destination $licenseDirectory
$runtime = Get-Item -LiteralPath (Join-Path $OutputDirectory 'd3d10warp.dll')
Write-Output "WARP $warpVersion deployed: $($runtime.FullName), $($runtime.Length) bytes, version $($runtime.VersionInfo.FileVersion)"
