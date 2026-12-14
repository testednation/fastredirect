param(
  [ValidateSet('Status', 'OpenDefaultApps', 'TestUrl')]
  [string]$Action = 'Status',
  [string]$Url = 'https://example.com/'
)

$ErrorActionPreference = 'Stop'
$clsidFolder = '{7A5E8C42-3D91-4B76-9F2E-8C4D1E6A9B03}'
$clsidPreview = '{7A5E8C42-3D91-4B76-9F2E-8C4D1E6A9B04}'

function Get-RegisteredShellDll {
  foreach ($hive in @('HKLM', 'HKCU')) {
    $k = "Registry::$hive\Software\Classes\CLSID\$clsidFolder\InProcServer32"
    if (Test-Path -LiteralPath $k) {
      $val = (Get-ItemProperty -LiteralPath $k).'(default)'
      if ($val -and (Test-Path -LiteralPath $val)) { return $val }
    }
  }
  $sibling = Join-Path $PSScriptRoot 'UltraViewShell.dll'
  if (Test-Path -LiteralPath $sibling) { return $sibling }
  return ''
}

switch ($Action) {
  'Status' {
    Write-Host '=== UltraView Web Shell Browser Status ==='
    $dll64 = Get-RegisteredShellDll
    Write-Host "  Shell DLL (64-bit)  : $(if ($dll64) { $dll64 } else { '(not registered)' })"
    $k86 = "Registry::HKLM\Software\Classes\WOW6432Node\CLSID\$clsidFolder\InProcServer32"
    $dll86 = if (Test-Path -LiteralPath $k86) { (Get-ItemProperty -LiteralPath $k86).'(default)' } else { '(not registered)' }
    Write-Host "  Shell DLL (32-bit)  : $dll86"
    $protos = @('www', 'web', 'uv', 'ultraview')
    $activeProtos = @()
    foreach ($p in $protos) {
      if ((Test-Path "Registry::HKCU\Software\Classes\$p\shell\open\command") -or
          (Test-Path "Registry::HKLM\Software\Classes\$p\shell\open\command")) {
        $activeProtos += "${p}://"
      }
    }
    Write-Host "  Custom Protocols    : $(if ($activeProtos.Count) { $activeProtos -join ', ' } else { '(none)' })"
    $regApp = (Test-Path 'Registry::HKLM\Software\Clients\StartMenuInternet\UltraViewWeb') -or
              (Test-Path 'Registry::HKCU\Software\Clients\StartMenuInternet\UltraViewWeb')
    Write-Host "  Default Apps Browser: $(if ($regApp) { 'Registered (http, https, ftp, .html, .htm, .uvweb)' } else { 'Not registered' })"
    foreach ($p in @('http', 'https')) {
      $ucPath = "Registry::HKCU\Software\Microsoft\Windows\Shell\Associations\UrlAssociations\$p\UserChoice"
      $prog = if (Test-Path -LiteralPath $ucPath) { (Get-ItemProperty -LiteralPath $ucPath).ProgId } else { '(system default)' }
      Write-Host "  Active $p handler  : $prog"
    }
    Write-Host ''
    Write-Host 'Quick tips:'
    Write-Host '  - In File Explorer address bar (any folder): type www://google.com, web://github.com, or uv://localhost:3000'
    Write-Host '  - Inside UltraView Web (This PC -> UltraView Web): type http://, https://, www., localhost:PORT, IP, file path, or search text'
    Write-Host '  - To open plain http://, https://, and www. directly in File Explorer, run:'
    Write-Host '      powershell -ExecutionPolicy Bypass -File .\switch_shell_browser.ps1 -Action OpenDefaultApps'
  }
  'OpenDefaultApps' {
    Write-Host 'Opening Windows Settings -> Default Apps (select "UltraView Web" for HTTP/HTTPS)...'
    Start-Process 'ms-settings:defaultapps'
  }
  'TestUrl' {
    $dll = Get-RegisteredShellDll
    if (-not $dll) { throw 'UltraViewShell.dll is not registered. Run regsvr32 UltraViewShell.dll first.' }
    Write-Host "Launching in-Explorer URL via OpenUrlW: $Url"
    Start-Process -FilePath 'rundll32.exe' -ArgumentList "`"$dll`",OpenUrlW `"$Url`""
  }
}
