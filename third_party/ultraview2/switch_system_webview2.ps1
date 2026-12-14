param(
  [ValidateSet('Status', 'Enable', 'Disable')]
  [string]$Action = 'Status',
  [string]$UltraViewRoot = '',
  [ValidateSet('Auto', 'Machine', 'User')]
  [string]$Scope = 'Auto'
)

$ErrorActionPreference = 'Stop'

$wv2Guid = '{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}'
$is64Os = [Environment]::Is64BitOperatingSystem
$hklmBase = if ($is64Os) { 'HKLM:\SOFTWARE\WOW6432Node\Microsoft\EdgeUpdate' } else { 'HKLM:\SOFTWARE\Microsoft\EdgeUpdate' }
$hkcuBase = 'HKCU:\SOFTWARE\Microsoft\EdgeUpdate'

$hklmClientsKey = "$hklmBase\Clients\$wv2Guid"
$hklmStateKey   = "$hklmBase\ClientState\$wv2Guid"
$hkcuClientsKey = "$hkcuBase\Clients\$wv2Guid"
$hkcuStateKey   = "$hkcuBase\ClientState\$wv2Guid"

$hklmBackupKey  = 'HKLM:\SOFTWARE\UltraView2\Backup'
$hkcuBackupKey  = 'HKCU:\SOFTWARE\UltraView2\Backup'

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)

function Show-KeyInfo([string]$Label, [string]$ClientsKey, [string]$StateKey, [string]$BackupKey) {
  Write-Host "--- $Label ---"
  if (Test-Path $ClientsKey) {
    $p = Get-ItemProperty $ClientsKey
    Write-Host "  Clients.pv        : $($p.pv)"
    Write-Host "  Clients.location  : $($p.location)"
    Write-Host "  Clients.name      : $($p.name)"
  } else {
    Write-Host "  Clients           : (not registered)"
  }
  if (Test-Path $StateKey) {
    $s = Get-ItemProperty $StateKey
    $ebExists = ($s.EBWebView -and (Test-Path -LiteralPath $s.EBWebView))
    Write-Host "  ClientState.pv    : $($s.pv)"
    Write-Host "  ClientState.EBWV  : $($s.EBWebView) (exists=$ebExists)"
  } else {
    Write-Host "  ClientState       : (not registered)"
  }
  if (Test-Path $BackupKey) {
    $b = Get-ItemProperty $BackupKey
    Write-Host "  Backup            : pv=$($b.pv) location=$($b.location) eb=$($b.EBWebView)"
  } else {
    Write-Host "  Backup            : (none)"
  }
}

function Show-Status {
  Write-Host '=== UltraView2 System-Wide WebView2 Status ==='
  Show-KeyInfo 'HKLM (Machine)' $hklmClientsKey $hklmStateKey $hklmBackupKey
  Show-KeyInfo 'HKCU (Current User)' $hkcuClientsKey $hkcuStateKey $hkcuBackupKey
}

function Backup-And-Register([string]$ClientsKey, [string]$StateKey, [string]$BackupKey, [string]$RuntimeVersion, [string]$RuntimeRoot, [string]$DisplayName) {
  $versionDir = Join-Path $RuntimeRoot $RuntimeVersion

  # Save backup once (do not overwrite an existing backup on re-enable)
  if (-not (Test-Path $BackupKey)) {
    New-Item -Path $BackupKey -Force | Out-Null
    $hadClients = Test-Path $ClientsKey
    $hadState = Test-Path $StateKey
    Set-ItemProperty -Path $BackupKey -Name 'HadClients' -Value ([int]$hadClients)
    Set-ItemProperty -Path $BackupKey -Name 'HadState' -Value ([int]$hadState)
    if ($hadClients) {
      $c = Get-ItemProperty $ClientsKey
      if ($null -ne $c.pv)       { Set-ItemProperty -Path $BackupKey -Name 'pv' -Value $c.pv }
      if ($null -ne $c.location) { Set-ItemProperty -Path $BackupKey -Name 'location' -Value $c.location }
      if ($null -ne $c.name)     { Set-ItemProperty -Path $BackupKey -Name 'name' -Value $c.name }
    }
    if ($hadState) {
      $s = Get-ItemProperty $StateKey
      if ($null -ne $s.EBWebView) { Set-ItemProperty -Path $BackupKey -Name 'EBWebView' -Value $s.EBWebView }
      if ($null -ne $s.pv)        { Set-ItemProperty -Path $BackupKey -Name 'state_pv' -Value $s.pv }
    }
  }

  New-Item -Path $ClientsKey -Force | Out-Null
  Set-ItemProperty -Path $ClientsKey -Name 'pv' -Value $RuntimeVersion
  Set-ItemProperty -Path $ClientsKey -Name 'location' -Value $RuntimeRoot
  Set-ItemProperty -Path $ClientsKey -Name 'name' -Value $DisplayName

  New-Item -Path $StateKey -Force | Out-Null
  Set-ItemProperty -Path $StateKey -Name 'pv' -Value $RuntimeVersion
  Set-ItemProperty -Path $StateKey -Name 'EBWebView' -Value $versionDir
}

function Restore-From-Backup([string]$ClientsKey, [string]$StateKey, [string]$BackupKey) {
  if (-not (Test-Path $BackupKey)) { return $false }
  $b = Get-ItemProperty $BackupKey

  if ($b.HadClients -eq 1) {
    New-Item -Path $ClientsKey -Force | Out-Null
    if ($null -ne $b.pv)       { Set-ItemProperty -Path $ClientsKey -Name 'pv' -Value $b.pv } else { Remove-ItemProperty -Path $ClientsKey -Name 'pv' -ErrorAction SilentlyContinue }
    if ($null -ne $b.location) { Set-ItemProperty -Path $ClientsKey -Name 'location' -Value $b.location } else { Remove-ItemProperty -Path $ClientsKey -Name 'location' -ErrorAction SilentlyContinue }
    if ($null -ne $b.name)     { Set-ItemProperty -Path $ClientsKey -Name 'name' -Value $b.name } else { Remove-ItemProperty -Path $ClientsKey -Name 'name' -ErrorAction SilentlyContinue }
  } else {
    Remove-Item -Path $ClientsKey -Recurse -Force -ErrorAction SilentlyContinue
  }

  if ($b.HadState -eq 1) {
    New-Item -Path $StateKey -Force | Out-Null
    if ($null -ne $b.EBWebView) { Set-ItemProperty -Path $StateKey -Name 'EBWebView' -Value $b.EBWebView } else { Remove-ItemProperty -Path $StateKey -Name 'EBWebView' -ErrorAction SilentlyContinue }
    if ($null -ne $b.state_pv)  { Set-ItemProperty -Path $StateKey -Name 'pv' -Value $b.state_pv } else { Remove-ItemProperty -Path $StateKey -Name 'pv' -ErrorAction SilentlyContinue }
  } else {
    Remove-Item -Path $StateKey -Recurse -Force -ErrorAction SilentlyContinue
  }

  Remove-Item -Path $BackupKey -Recurse -Force -ErrorAction SilentlyContinue
  return $true
}

function Stage-ArchRuntime([string]$SourceDir, [string]$DestDir) {
  if (-not $SourceDir -or -not (Test-Path -LiteralPath $SourceDir)) { return $false }
  $loader = Join-Path $SourceDir 'EmbeddedBrowserWebView.dll'
  if (-not (Test-Path -LiteralPath $loader)) {
    $loader = Join-Path $SourceDir 'WebView2Loader.dll'
  }
  if (-not (Test-Path -LiteralPath $loader)) { return $false }

  New-Item -ItemType Directory -Force -Path $DestDir | Out-Null
  $srcResolved = (Resolve-Path -LiteralPath $SourceDir).Path
  $dstResolved = (Resolve-Path -LiteralPath $DestDir).Path
  if ($srcResolved -ne $dstResolved) {
    Copy-Item -LiteralPath $loader -Destination (Join-Path $DestDir 'EmbeddedBrowserWebView.dll') -Force
    Get-ChildItem -LiteralPath $SourceDir -Filter '*.dll' | Copy-Item -Destination $DestDir -Force
    $resDir = Join-Path $SourceDir 'resources'
    if (Test-Path -LiteralPath $resDir) {
      Copy-Item -LiteralPath $resDir -Destination $DestDir -Recurse -Force
    }
  } elseif (-not (Test-Path -LiteralPath (Join-Path $DestDir 'EmbeddedBrowserWebView.dll'))) {
    Copy-Item -LiteralPath $loader -Destination (Join-Path $DestDir 'EmbeddedBrowserWebView.dll') -Force
  }
  return $true
}

if ($Action -eq 'Status') {
  Show-Status
  exit 0
}

if ($Scope -eq 'Machine' -and -not $isAdmin) {
  throw 'Administrator privileges are required for -Scope Machine.'
}
$useMachine = ($Scope -eq 'Machine') -or ($Scope -eq 'Auto' -and $isAdmin)

if ($Action -eq 'Enable') {
  if (-not $UltraViewRoot) {
    if ((Test-Path -LiteralPath (Join-Path $PSScriptRoot 'EmbeddedBrowserWebView.dll')) -or
        (Test-Path -LiteralPath (Join-Path $PSScriptRoot 'WebView2Loader.dll')) -or
        (Test-Path -LiteralPath (Join-Path $PSScriptRoot 'runtime'))) {
      $UltraViewRoot = $PSScriptRoot
    } else {
      $UltraViewRoot = Split-Path -Parent $PSScriptRoot
    }
  }
  $UltraViewRoot = (Resolve-Path -LiteralPath $UltraViewRoot).Path

  $versionFile = Join-Path $UltraViewRoot 'VERSION'
  $pv = if (Test-Path -LiteralPath $versionFile) { ((Get-Content -LiteralPath $versionFile -Raw).Trim() + '.0') } else { '0.4.1.0' }
  $runtimeVersion = '140.0.3.0'
  $runtimeRoot = Join-Path $UltraViewRoot 'runtime'
  $ebX64 = Join-Path $runtimeRoot "$runtimeVersion\EBWebView\x64"
  $ebX86 = Join-Path $runtimeRoot "$runtimeVersion\EBWebView\x86"

  # Locate x64 runtime payload (supports repo layout, installed layout, and pre-staged runtime layout)
  $x64Candidates = @(
    (Join-Path $UltraViewRoot 'out\webview2-loader-x64'),
    $ebX64,
    (Join-Path $UltraViewRoot 'x64'),
    $UltraViewRoot
  )
  $staged64 = $false
  foreach ($cand in $x64Candidates) {
    $probeDll = Join-Path $cand 'EmbeddedBrowserWebView.dll'
    if (-not (Test-Path -LiteralPath $probeDll)) { $probeDll = Join-Path $cand 'WebView2Loader.dll' }
    if (Test-Path -LiteralPath $probeDll) {
      # Verify PE machine type == AMD64 (0x8664)
      $bytes = [IO.File]::ReadAllBytes($probeDll)
      $peOff = [BitConverter]::ToInt32($bytes, 0x3C)
      $machine = [BitConverter]::ToUInt16($bytes, $peOff + 4)
      if ($machine -eq 0x8664) {
        $staged64 = Stage-ArchRuntime $cand $ebX64
        if ($staged64) { break }
      }
    }
  }

  # Locate x86 runtime payload (supports repo layout, installed layout, and pre-staged runtime layout)
  $x86Candidates = @(
    (Join-Path $UltraViewRoot 'out\webview2-loader-x86'),
    $ebX86,
    (Join-Path $UltraViewRoot 'x86'),
    (Join-Path $UltraViewRoot 'out\xp-x86'),
    $UltraViewRoot
  )
  $staged86 = $false
  foreach ($cand in $x86Candidates) {
    $probeDll = Join-Path $cand 'EmbeddedBrowserWebView.dll'
    if (-not (Test-Path -LiteralPath $probeDll)) { $probeDll = Join-Path $cand 'WebView2Loader.dll' }
    if (Test-Path -LiteralPath $probeDll) {
      $bytes = [IO.File]::ReadAllBytes($probeDll)
      $peOff = [BitConverter]::ToInt32($bytes, 0x3C)
      $machine = [BitConverter]::ToUInt16($bytes, $peOff + 4)
      if ($machine -eq 0x014C) {
        $staged86 = Stage-ArchRuntime $cand $ebX86
        if ($staged86) { break }
      }
    }
  }

  if (-not $staged64 -and -not $staged86) {
    throw "Could not locate x64 or x86 EmbeddedBrowserWebView.dll under $UltraViewRoot"
  }

  $displayName = "UltraView2 WebView2 Runtime ($pv)"
  if ($useMachine) {
    Backup-And-Register $hklmClientsKey $hklmStateKey $hklmBackupKey $runtimeVersion $runtimeRoot $displayName
  }
  # Also register HKCU so current-user lookups never hit stale per-user keys or cross-account errors
  Backup-And-Register $hkcuClientsKey $hkcuStateKey $hkcuBackupKey $runtimeVersion $runtimeRoot $displayName

  Write-Host "Enabled UltraView2 WebView2 runtime at: $runtimeRoot\$runtimeVersion (x64=$staged64, x86=$staged86, machine=$useMachine)"
  Show-Status
  exit 0
}

if ($Action -eq 'Disable') {
  $restoredAny = $false
  if ($useMachine) {
    if (Restore-From-Backup $hklmClientsKey $hklmStateKey $hklmBackupKey) { $restoredAny = $true }
  }
  if (Restore-From-Backup $hkcuClientsKey $hkcuStateKey $hkcuBackupKey) { $restoredAny = $true }

  if ($restoredAny) {
    Write-Host 'Restored previous Microsoft Edge WebView2 Runtime registration.'
  } else {
    Write-Host 'No UltraView2 backup found; nothing to restore.'
  }
  Show-Status
  exit 0
}
