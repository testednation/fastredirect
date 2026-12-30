param(
    [string]$Version = "2.3.0",
    [switch]$SkipVerify
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $root "dist"
$release = Join-Path $root "release"

# 1. Build both x64 and x86 release binaries
& (Join-Path $root "build.ps1") -Arch all -BuildType Release

# 2. Run verification suite unless skipped
if (-not $SkipVerify) {
    & (Join-Path $root "tests\verify_all.ps1")
    if ($LASTEXITCODE -ne 0) { throw "Verification suite failed!" }
}

New-Item -ItemType Directory -Force -Path $release | Out-Null

# 3. Build Inno Setup Installer
$isccCandidates = @(
    "C:\tools\inno\ISCC.exe",
    "C:\Users\Administrator\AppData\Local\Programs\Inno Setup 7\ISCC.exe",
    "C:\Program Files (x86)\Inno Setup 6\ISCC.exe",
    "C:\Program Files\Inno Setup 6\ISCC.exe"
)
$iscc = $isccCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw "Inno Setup compiler (ISCC.exe) not found!" }

Write-Host "=== Compiling Inno Setup Installer (v$Version) ===" -ForegroundColor Cyan
& $iscc "/DAppVersion=$Version" (Join-Path $root "installer\fastredirect.iss")
if ($LASTEXITCODE -ne 0) { throw "ISCC failed!" }

# 4. Build Portable ZIP (XP SP3 through Windows 11, x86 + x64)
Write-Host "=== Packaging Portable ZIP (v$Version) ===" -ForegroundColor Cyan
$stageZip = Join-Path $env:TEMP "FastRedirect-Portable-v$Version"
if (Test-Path $stageZip) { Remove-Item -Recurse -Force $stageZip }
New-Item -ItemType Directory -Force -Path $stageZip | Out-Null
Copy-Item "$dist\*" $stageZip -Recurse -Force
Copy-Item (Join-Path $root "README.md") $stageZip -Force
Copy-Item (Join-Path $root "LICENSE") $stageZip -Force
Copy-Item (Join-Path $root "assets\fastredirect.ico") $stageZip -Force

$zipOut = Join-Path $release "FastRedirect-Portable-v$Version.zip"
if (Test-Path $zipOut) { Remove-Item $zipOut -Force }
Compress-Archive -Path "$stageZip\*" -DestinationPath $zipOut -CompressionLevel Optimal
Remove-Item -Recurse -Force $stageZip

# 5. Compute SHA-256 checksums
$setupOut = Join-Path $release "FastRedirect-Setup-v$Version.exe"
$sumsPath = Join-Path $release "SHA256SUMS.txt"
$lines = @()
foreach ($f in @($setupOut, $zipOut)) {
    $h = (Get-FileHash -Algorithm SHA256 $f).Hash.ToLower()
    $name = Split-Path -Leaf $f
    $size = (Get-Item $f).Length
    $lines += "$h  $name"
    Write-Host ("  {0,-36} {1,10:N0} bytes  SHA256={2}" -f $name, $size, $h) -ForegroundColor Green
}
Set-Content -Path $sumsPath -Value ($lines -join "`r`n") -Encoding ASCII
Write-Host "=== Release artifacts ready in $release ===" -ForegroundColor Green
