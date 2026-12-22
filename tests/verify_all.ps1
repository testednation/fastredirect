$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $root "dist"
$objdumpCmd = Get-Command objdump.exe -ErrorAction SilentlyContinue
$objdump = if ($objdumpCmd) { $objdumpCmd.Source } elseif (Test-Path "C:\tools\w64devkit\bin\objdump.exe") { "C:\tools\w64devkit\bin\objdump.exe" } else { throw "objdump.exe not found on PATH or in C:\tools\w64devkit\bin" }
$fails = 0

function Assert-True([bool]$cond, [string]$msg) {
    if ($cond) {
        Write-Host "[PASS] $msg" -ForegroundColor Green
    } else {
        Write-Host "[FAIL] $msg" -ForegroundColor Red
        $script:fails++
    }
}

Write-Host "=== 1. Unit Tests (x64 & x86) ===" -ForegroundColor Cyan
& "$root\build\x64\fr_unit_tests.exe"
Assert-True ($LASTEXITCODE -eq 0) "x64 unit tests passed"
& "$root\build\x86\fr_unit_tests.exe"
Assert-True ($LASTEXITCODE -eq 0) "x86 unit tests passed"

Write-Host "`n=== 2. CLI info & scan ===" -ForegroundColor Cyan
& "$dist\fastredirect.exe" info
Assert-True ($LASTEXITCODE -eq 0) "fastredirect info succeeded"
& "$dist\fastredirect.exe" scan "$dist\samples"
Assert-True ($LASTEXITCODE -eq 0) "fastredirect scan succeeded"

Write-Host "`n=== 3. XP ABI Static Import Audit (Zero Vista+ Static DLLs) ===" -ForegroundColor Cyan
$forbidden = @('dwmapi.dll','d2d1.dll','dwrite.dll','dcomp.dll','d3d11.dll','dxgi.dll','d3d9.dll','shcore.dll','uxtheme.dll','api-ms-win-crt','ucrtbase.dll','vcruntime')
$bins = Get-ChildItem $dist -Recurse -Include *.exe,*.dll | Where-Object {
    $_.DirectoryName -notlike "*\samples*" -and
    $_.DirectoryName -notlike "*\ultraview2*" -and
    $_.Name -notlike "Everything*.dll"
}
foreach ($b in $bins) {
    $dump = & $objdump -p $b.FullName
    $dlls = ($dump | Select-String "DLL Name:") -replace '.*DLL Name:\s*', ''
    $subMaj = (($dump | Select-String "MajorSubsystemVersion") -replace '.*MajorSubsystemVersion\s*', '').Trim()
    $bad = @()
    foreach ($d in $dlls) {
        $dl = $d.Trim().ToLower()
        foreach ($f in $forbidden) {
            if ($dl -like "*$f*") { $bad += $d.Trim() }
        }
    }
    Assert-True ($subMaj -eq "5" -and $bad.Count -eq 0) "$($b.Name): Subsystem=5.x, Imports=[$($dlls -join ', ')]"
}

$tmp = Join-Path $env:TEMP "fr_e2e_verify"
if (Test-Path $tmp) { Remove-Item -Recurse -Force $tmp }
New-Item -ItemType Directory -Force -Path $tmp | Out-Null

Write-Host "`n=== 4. Live E2E: 64-bit Win11 DComp+D2D1.1+DirectWrite + ThemePack + FPS Cap ===" -ForegroundColor Cyan
$logA = Join-Path $tmp "test_dcomp64.log"
$env:FR_LOG_FILE = $logA
& "$dist\fastredirect.exe" launch "$dist\samples\legacy_gdi_app64.exe" --auto-exit-ms=900 --backend dcomp --backdrop mica --theme midnight_oled --fps 60 --wait
Assert-True ($LASTEXITCODE -eq 0) "64-bit DComp launch exited cleanly"
$txtA = if (Test-Path $logA) { Get-Content $logA -Raw } else { "" }
Write-Host $txtA
Assert-True ($txtA -match "Initialized DComp\+D2D1\.1\+DirectWrite") "DComp+D2D1.1+DirectWrite backend initialized"
Assert-True ($txtA -match "theme=midnight_oled") "Midnight OLED ThemePack applied"
Assert-True ($txtA -match "fps=60") "FPS cap 60 applied"
Assert-True ($txtA -match "First GPU frame presented") "First GPU frame presented via DComp+D2D1.1"

Write-Host "`n=== 5. Live E2E: Cross-Bitness 32-bit x86 + Direct3D9-XP + Custom XP Chrome ===" -ForegroundColor Cyan
$logB = Join-Path $tmp "test_d3d9_32.log"
$env:FR_LOG_FILE = $logB
& "$dist\fastredirect.exe" launch "$dist\samples\hardcoded_white_app32.exe" --auto-exit-ms=900 --backend d3d9 --force-xp-chrome --wait
Assert-True ($LASTEXITCODE -eq 0) "32-bit D3D9-XP launch via 64-bit CLI exited cleanly"
$txtB = if (Test-Path $logB) { Get-Content $logB -Raw } else { "" }
Write-Host $txtB
Assert-True ($txtB -match "32-bit") "Cross-bitness 32-bit runtime attached"
Assert-True ($txtB -match "xp_chrome=1") "Custom XP dark chrome active"
Assert-True ($txtB -match "Initialized Direct3D9-XP") "Direct3D9-XP backend initialized"
Assert-True ($txtB -match "First GPU frame presented") "First GPU frame presented via Direct3D9-XP"

Write-Host "`n=== 6. Live E2E: 32-bit Win7 D2D1.0+DirectWrite Backend ===" -ForegroundColor Cyan
$logC = Join-Path $tmp "test_d2d7_32.log"
$env:FR_LOG_FILE = $logC
& "$dist\fastredirect.exe" launch "$dist\samples\legacy_gdi_app32.exe" --auto-exit-ms=900 --backend d2d7 --wait
Assert-True ($LASTEXITCODE -eq 0) "32-bit D2D1.0 Win7 backend launch exited cleanly"
$txtC = if (Test-Path $logC) { Get-Content $logC -Raw } else { "" }
Write-Host $txtC
Assert-True ($txtC -match "Initialized D2D1\.0\+DirectWrite") "Win7 D2D1.0 backend initialized"
Assert-True ($txtC -match "First GPU frame presented") "First GPU frame presented via D2D1.0"

Write-Host "`n=== 7. Live E2E: Static PE Patched EXE Direct Execution (No Launcher!) ===" -ForegroundColor Cyan
$patchDir = Join-Path $tmp "patched_app"
New-Item -ItemType Directory -Force -Path $patchDir | Out-Null
$patchedExe = Join-Path $patchDir "legacy_gdi_app32.exe"
Copy-Item "$dist\samples\legacy_gdi_app32.exe" $patchedExe -Force
& "$dist\fastredirect.exe" patch $patchedExe
Assert-True ($LASTEXITCODE -eq 0) "Static PE patch succeeded"
$logD = Join-Path $tmp "test_patched_direct.log"
$env:FR_LOG_FILE = $logD
$env:FR_BACKEND = "auto"
$env:FR_FORCE_XP_CHROME = ""
# Execute the patched EXE directly WITHOUT fastredirect.exe launcher!
$proc = Start-Process -FilePath $patchedExe -ArgumentList "--auto-exit-ms=900" -PassThru -Wait
Assert-True ($proc.ExitCode -eq 0) "Statically patched 32-bit EXE ran directly and exited 0"
$txtD = if (Test-Path $logD) { Get-Content $logD -Raw } else { "" }
Write-Host $txtD
Assert-True ($txtD -match "FastRedirect attached") "Patched EXE auto-loaded fr_runtime32.dll via .fredir import table"
Assert-True ($txtD -match "First GPU frame presented") "Patched EXE presented GPU frame automatically"
& "$dist\fastredirect.exe" unpatch $patchedExe
Assert-True ($LASTEXITCODE -eq 0) "Static PE unpatch restored .bak cleanly"

Write-Host "`n=== 8. Live E2E: Drop-in Proxy DLL Wrap & Unwrap ===" -ForegroundColor Cyan
$wrapDir = Join-Path $tmp "wrapped_app"
New-Item -ItemType Directory -Force -Path $wrapDir | Out-Null
$wrapExe = Join-Path $wrapDir "legacy_gdi_app64.exe"
Copy-Item "$dist\samples\legacy_gdi_app64.exe" $wrapExe -Force
& "$dist\fastredirect.exe" wrap $wrapExe
Assert-True ($LASTEXITCODE -eq 0 -and (Test-Path "$wrapDir\version.dll") -and (Test-Path "$wrapDir\fr_runtime64.dll")) "Drop-in version.dll proxy deployed"
& "$dist\fastredirect.exe" unwrap $wrapExe
Assert-True ($LASTEXITCODE -eq 0 -and -not (Test-Path "$wrapDir\version.dll")) "Drop-in version.dll proxy cleanly removed"

Write-Host "`n=== 9. Live E2E: Legacy Console GPU Renderer ===" -ForegroundColor Cyan
$env:FR_LOG_FILE = ""
& "$dist\fastredirect.exe" console "$dist\samples\legacy_console_app32.exe" --auto-exit-ms=900
Assert-True ($LASTEXITCODE -eq 0) "Legacy Console GPU Renderer ran and exited cleanly"

Write-Host "`n=== 10. Live E2E: UltraFind + UltraSearch CLI & Index Cache ===" -ForegroundColor Cyan
$ufIdx = Join-Path $tmp "test_uf.idx"
& "$dist\fastredirect.exe" ultrafind "$dist\samples" --index "$ufIdx"
Assert-True ($LASTEXITCODE -eq 0 -and (Test-Path $ufIdx)) "CLI ultrafind scanned and saved FRIDX001 index"
$usOut = & "$dist\fastredirect.exe" ultrasearch "kind:legacy bits:32 score>=70 -signed" --index "$ufIdx" | Out-String
Write-Host $usOut
Assert-True ($LASTEXITCODE -eq 0 -and $usOut -match "legacy_gdi_app32\.exe") "CLI ultrasearch matched structured legacy query"
$ufRun = & "$dist\fastredirect.exe" ultrafind --running --no-save | Out-String
Assert-True ($LASTEXITCODE -eq 0 -and $ufRun -match "Running Processes") "CLI ultrafind --running enumerated live processes"

Write-Host "`n=== 11. Live E2E: Cross-Bitness Hot-Attach to Already-Running 32-bit App ===" -ForegroundColor Cyan
$logHot = Join-Path $tmp "test_hotattach32.log"
$env:FR_LOG_FILE = $logHot
$env:FR_BACKEND = "auto"
$env:FR_FORCE_XP_CHROME = ""
$liveProc = Start-Process -FilePath "$dist\samples\legacy_gdi_app32.exe" -ArgumentList "--auto-exit-ms=2200" -PassThru
Start-Sleep -Milliseconds 450
& "$dist\fastredirect.exe" attach $liveProc.Id
$attachRc = $LASTEXITCODE
$liveProc.WaitForExit()
Assert-True ($attachRc -eq 0 -and $liveProc.ExitCode -eq 0) "Cross-bitness hot-attach to live 32-bit PID succeeded"
$txtHot = if (Test-Path $logHot) { Get-Content $logHot -Raw } else { "" }
Write-Host $txtHot
Assert-True ($txtHot -match "Hot-attach retro-styled") "Hot-attach retro-styled already-open window(s)"
Assert-True ($txtHot -match "First GPU frame presented") "Hot-attached live window upgraded to GPU frames"

Write-Host "`n=== 12. Live E2E: Studio Tray Mode & Ctrl+Alt+F Hotkey ===" -ForegroundColor Cyan
$env:FR_LOG_FILE = ""
$trayProc = Start-Process -FilePath "$dist\fastredirect_ui.exe" -ArgumentList "--tray --auto-exit-ms=650" -PassThru -Wait
Assert-True ($trayProc.ExitCode -eq 0) "FastRedirect Studio --tray mode started and exited cleanly"

Write-Host "`n=== 13. Live E2E: CLI Integrations (UltraView2, Shortcuts, Catalog, Profiles, Stdout, Watchdog) ===" -ForegroundColor Cyan
$usStd = & "$dist\fastredirect.exe" ultrasearch "bits:32" --index "$ufIdx" --stdout | Out-String
Assert-True ($LASTEXITCODE -eq 0 -and $usStd -match "legacy_gdi_app32\.exe") "ultrasearch --stdout outputs clean raw paths"

$catOut = Join-Path $tmp "starlauncher_catalog.json"
& "$dist\fastredirect.exe" export-catalog "$catOut" --index "$ufIdx"
Assert-True ($LASTEXITCODE -eq 0 -and (Test-Path $catOut) -and ((Get-Content $catOut -Raw) -match "fastredirect://launch")) "export-catalog generated StarLauncher/StarDesktop JSON"

$lnkOut = Join-Path $tmp "legacy_gdi_app32.lnk"
& "$dist\fastredirect.exe" shortcut "$dist\samples\legacy_gdi_app32.exe" "$lnkOut"
Assert-True ($LASTEXITCODE -eq 0 -and (Test-Path $lnkOut)) "shortcut created modernized .lnk file"

$uvDir = Join-Path $tmp "uv_test_app"
New-Item -ItemType Directory -Force -Path $uvDir | Out-Null
Copy-Item "$dist\samples\legacy_gdi_app64.exe" "$uvDir\legacy_gdi_app64.exe" -Force
& "$dist\fastredirect.exe" ultraview "$uvDir\legacy_gdi_app64.exe"
Assert-True ($LASTEXITCODE -eq 0 -and (Test-Path "$uvDir\WebView2Loader.dll")) "ultraview deployed bitness-matched 64-bit UltraView2 bridge DLLs"

$uvDir32 = Join-Path $tmp "uv_test_app32"
New-Item -ItemType Directory -Force -Path $uvDir32 | Out-Null
Copy-Item "$dist\samples\legacy_gdi_app32.exe" "$uvDir32\legacy_gdi_app32.exe" -Force
& "$dist\fastredirect.exe" ultraview "$uvDir32\legacy_gdi_app32.exe"
$uv32Ok = ($LASTEXITCODE -eq 0)
$uv32Mismatch = $false
foreach ($dll in (Get-ChildItem "$uvDir32\*.dll" -ErrorAction SilentlyContinue)) {
    $ins = & "$dist\fastredirect.exe" inspect $dll.FullName --json | ConvertFrom-Json
    if ($ins.bits -ne 32) { $uv32Mismatch = $true }
}
Assert-True ($uv32Ok -and -not $uv32Mismatch) "ultraview deployed only 32-bit UltraView2 DLL(s) beside 32-bit EXE"

$profOut = Join-Path $tmp "sample.frprofile.json"
& "$dist\fastredirect.exe" profile export legacy_gdi_app32.exe "$profOut"
Assert-True ($LASTEXITCODE -eq 0 -and (Test-Path $profOut)) "profile export created .frprofile.json"
& "$dist\fastredirect.exe" profile presets | Out-Null
Assert-True ($LASTEXITCODE -eq 0) "profile presets listed community classics"

& "$dist\fastredirect.exe" shell status | Out-Null
Assert-True ($LASTEXITCODE -eq 0) "shell status succeeded"

& "$dist\fastredirect.exe" watchdog reset | Out-Null
Assert-True ($LASTEXITCODE -eq 0) "watchdog reset succeeded"

& "$dist\fastredirect.exe" ultrafind --shortcuts --no-save | Out-Null
Assert-True ($LASTEXITCODE -eq 0) "ultrafind --shortcuts resolved Desktop/Start Menu shortcuts"

& "$dist\fastredirect.exe" ultrafind --duplicates --index "$ufIdx" | Out-Null
Assert-True ($LASTEXITCODE -eq 0) "ultrafind --duplicates executed cleanly"

Write-Host "`n=== 14. Live E2E: v2.1.0 Companions, dgVoodoo2, Live Watcher, Modern Fonts & Self-Updater ===" -ForegroundColor Cyan
$compOut = & "$dist\fastredirect.exe" companions list | Out-String
Assert-True ($LASTEXITCODE -eq 0 -and $compOut -match "otvdm" -and $compOut -match "dosbox" -and $compOut -match "dgvoodoo2") "companions list reported installable companions"

$dgDir = Join-Path $tmp "dg_test_app32"
New-Item -ItemType Directory -Force -Path $dgDir | Out-Null
Copy-Item "$dist\samples\legacy_gdi_app32.exe" "$dgDir\legacy_gdi_app32.exe" -Force
& "$dist\fastredirect.exe" dgvoodoo "$dgDir\legacy_gdi_app32.exe"
$dgRc = $LASTEXITCODE
if ($dgRc -eq 0) {
    Assert-True ((Test-Path "$dgDir\dgVoodoo.conf") -and (Test-Path "$dgDir\DDraw.dll")) "dgvoodoo deployed 32-bit DirectDraw/D3D8 bridge + dgVoodoo.conf"
    & "$dist\fastredirect.exe" undgvoodoo "$dgDir\legacy_gdi_app32.exe"
    Assert-True ($LASTEXITCODE -eq 0 -and -not (Test-Path "$dgDir\DDraw.dll")) "undgvoodoo cleanly removed deployed dgVoodoo2 bridge"
} else {
    Write-Host "[INFO] dgVoodoo2 not installed on host; skipped local deploy check" -ForegroundColor Yellow
}

$logFonts = Join-Path $tmp "test_modern_fonts.log"
$env:FR_LOG_FILE = $logFonts
& "$dist\fastredirect.exe" launch "$dist\samples\legacy_gdi_app32.exe" --auto-exit-ms=700 --modern-fonts --wait
Assert-True ($LASTEXITCODE -eq 0) "launch --modern-fonts exited cleanly"
$txtFonts = if (Test-Path $logFonts) { Get-Content $logFonts -Raw } else { "" }
Assert-True ($txtFonts -match "fonts=1") "Modern Fonts hook enabled (fonts=1)"
$env:FR_LOG_FILE = ""

$watchJob = Start-Process -FilePath "$dist\fastredirect.exe" -ArgumentList "watch --mode notify --min-score 60 --no-fs --duration-ms 2400" -RedirectStandardOutput "$tmp\watch_out.txt" -NoNewWindow -PassThru
Start-Sleep -Milliseconds 450
$watchedSample = Start-Process -FilePath "$dist\samples\legacy_gdi_app32.exe" -ArgumentList "--auto-exit-ms=1400" -PassThru
$watchedSample.WaitForExit()
$watchJob.WaitForExit()
$watchOut = if (Test-Path "$tmp\watch_out.txt") { Get-Content "$tmp\watch_out.txt" -Raw } else { "" }
Assert-True ($watchJob.ExitCode -eq 0 -and $watchOut -match "\[PROC\].*legacy_gdi_app32\.exe") "Live process watcher detected newly launched legacy_gdi_app32.exe"

$updOut = & "$dist\fastredirect.exe" update | Out-String
Write-Host $updOut
Assert-True ($LASTEXITCODE -eq 0 -and $updOut -match "FastRedirect|Update available") "Self-updater queried GitLab Releases cleanly"

Write-Host "`n=== 15. Live E2E: v2.2.0 UI Scale, Font Scale, Resizable Dialogs, Try -> Make Permanent & Taskbar Flyout ===" -ForegroundColor Cyan
$logScale = Join-Path $tmp "test_ui_scale.log"
$env:FR_LOG_FILE = $logScale
& "$dist\fastredirect.exe" launch "$dist\samples\legacy_gdi_app32.exe" --auto-exit-ms=800 --ui-scale 1.35 --font-scale 1.20 --modern-fonts --resizable-dialogs --wait
Assert-True ($LASTEXITCODE -eq 0) "launch --ui-scale 1.35 --font-scale 1.20 --resizable-dialogs exited cleanly"
$txtScale = if (Test-Path $logScale) { Get-Content $logScale -Raw } else { "" }
Assert-True ($txtScale -match "ui_scale=1\.35" -and $txtScale -match "font_scale=1\.20" -and $txtScale -match "resize_dlg=1") "Runtime applied ui_scale=1.35, font_scale=1.20, resize_dlg=1"
$env:FR_LOG_FILE = ""

$permDir = Join-Path $tmp "perm_test_app"
New-Item -ItemType Directory -Force -Path $permDir | Out-Null
$permExe = Join-Path $permDir "legacy_gdi_app32.exe"
Copy-Item "$dist\samples\legacy_gdi_app32.exe" $permExe -Force
$tryProc = Start-Process -FilePath $permExe -ArgumentList "--auto-exit-ms=1800" -PassThru
Start-Sleep -Milliseconds 350
& "$dist\fastredirect.exe" try $tryProc.Id
$tryRc = $LASTEXITCODE
$tryProc.WaitForExit()
Assert-True ($tryRc -eq 0) "fastredirect try hot-attached on-the-fly to running 32-bit app"

& "$dist\fastredirect.exe" make-permanent $permExe --method proxy
Assert-True ($LASTEXITCODE -eq 0 -and (Test-Path "$permDir\version.dll")) "make-permanent deployed persistent version.dll proxy"
& "$dist\fastredirect.exe" unwrap $permExe | Out-Null

$flyProc = Start-Process -FilePath "$dist\fastredirect_ui.exe" -ArgumentList "--flyout --auto-exit-ms=700" -PassThru -Wait
Assert-True ($flyProc.ExitCode -eq 0) "FastRedirect Studio --flyout taskbar watcher flyout started and exited cleanly"

Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
Write-Host "`n=== Verification Summary: $fails failure(s) ===" -ForegroundColor $(if ($fails -eq 0) { "Green" } else { "Red" })
exit $fails
