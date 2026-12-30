<p align="center">
  <img src="assets/fastredirect.png" alt="FastRedirect Icon" width="160" height="160" />
</p>

<h1 align="center">FastRedirect</h1>

<p align="center">
  <strong>Legacy Win32 / DOS / Console GPU Translator, Modern Styling Engine, Static PE Patcher &amp; Runtime Wrapper</strong><br/>
  Runs natively on <strong>Windows XP SP3 through Windows 11</strong> (<code>x86</code> &amp; <code>x64</code>) with zero Vista+ static imports.
</p>

---

## Overview

**FastRedirect** scans for legacy Windows applications (16-bit DOS/Win16 through Win32 XP–11 and legacy console apps) and modernizes them with:

- **Tiered GDI-to-GPU Translation + Memory-DC Vector/DirectWrite Replay**: Intercepts core Win32 GDI/USER32 rendering (`BeginPaint`/`EndPaint`, `FillRect`, `Rectangle`, `RoundRect`, `Ellipse`, `LineTo`, `ExtTextOutW`, `DrawTextW`, `BitBlt`/`StretchBlt`, `CreateCompatibleDC`/`DeleteDC`) with shared GDI-interop surfaces AND vector/text command recording on offscreen memory DCs so flicker-free double-buffered legacy apps replay natively at full monitor DPI.
- **Full Smart-Dark, 6 Theme Packs & Modern Styling Pipeline**:
  - **6 Built-in Theme Packs**: `Win11 Dark`, `Mica Light`, `Midnight OLED`, `Solarized Dark`, `Retro Aero`, and `XP Luna Dark` (selectable per-app, via `--theme`, or live via the in-app tweaker).
  - **Windows 11**: DWM Mica / Mica Alt / Acrylic (`DWMWA_SYSTEMBACKDROP_TYPE`), Dark Titlebar (`DWMWA_USE_IMMERSIVE_DARK_MODE`), Rounded Corners, and `uxtheme.dll` dark scrollbars/menus (`DarkMode_Explorer`).
  - **Windows 10**: Acrylic/Blur composition (`SetWindowCompositionAttribute`), Dark Titlebar, and dark `uxtheme` controls.
  - **Windows 7 / Vista**: DWM BlurBehind (`DwmEnableBlurBehindWindow`) + dark control theming.
  - **Windows XP SP3 (or `--force-xp-chrome` on any OS)**: Custom rounded dark non-client frame (`WM_NCCALCSIZE` / `WM_NCPAINT` / `WM_NCHITTEST`) with Win11-style caption buttons.
  - **Client-Area Dark Mode**: `GetSysColor` / `GetSysColorBrush` / `WM_CTLCOLOR*` remapping plus an embedded **HLSL Smart-Dark Luminance Shader** (PS 4.0 on D3D11, PS 2.0 on D3D9, with CPU fallback) for apps that hardcode literal `RGB(255,255,255)`.
- **Lotus-Style UI & Font Resizer (`--ui-scale`, `--font-scale`, `--resizable-dialogs`)**:
  - **Arbitrary GPU UI Zoom (`--ui-scale 1.25..2.0`) + Mouse Coordinate Remapping**: Scales tiny fixed-layout Win16/Win32 apps (such as Lotus 1-2-3, Organizer, Approach, Word Pro, VB6, Delphi) crisply via DirectWrite/GPU while remapping mouse coordinates by `1 / ui_scale` so spreadsheet cells and custom toolbars hit-test accurately.
  - **Resizable Fixed Dialogs & Control Reflow (`--resizable-dialogs`)**: Upgrades non-resizable dialogs (`#32770` / fixed frames) with `WS_THICKFRAME | WS_MAXIMIZEBOX`, anchors bottom-right OK/Cancel buttons, stretches lists/edits, and scales control fonts (`--font-scale`) cleanly on resize.
  - Built-in **Lotus 1-2-3** (`lotus123`) and **Lotus Organizer/Approach/Word Pro** (`lotus_suite`) Community Presets.
- **Taskbar Watcher Flyout (`--flyout` / `Ctrl+Alt+W`) & On-The-Fly Window Hook (`Ctrl+Alt+H` → "Make Permanent")**:
  - Optional dark Fluent **Taskbar Flyout** (left-click tray icon, `Ctrl+Alt+W`, or `fastredirect_ui.exe --flyout`) lists open windows with legacy scores, lets you pick `UI Scale`, `Modern Fonts`, and `Resize Dialogs`, click **Try Live Hook** on the fly (or press **`Ctrl+Alt+H`** on any active window), and once confirmed working, click **Make Permanent** (Proxy `version.dll`, Static PE Patch `.fredir`, or Always Auto-Hook) — or press **`[P]`** directly inside the `Ctrl+Shift+F12` Live Tweaker!
- **Live In-App Tweaker (`Ctrl+Shift+F12`), Live A/B Bypass (`Ctrl+Shift+F11`), Legacy Font Modernizer, Frame Pacer (`--fps N`) & Crash-Watchdog**:
  - Press **`Ctrl+Shift+F12`** inside any modernized app to toggle an on-screen GPU overlay to cycle Theme Packs, Smart-Dark mode/strength, HUD, VSync, XP Chrome, MemDC Vector Replay, Modern Fonts (`Segoe UI`/`Consolas`), or Live A/B Bypass and save straight to `fastredirect.json`.
  - Press **`Ctrl+Shift+F11`** anytime to toggle **Live A/B Bypass** and compare original GDI vs. modernized output in real time without restarting.
  - Enable **`--modern-fonts`** (`modernize_fonts: true`) to transparently remap legacy bitmap/XP dialog fonts (`MS Sans Serif`, `MS Shell Dlg`, `Tahoma`, `System`, `Fixedsys`) to crisp ClearType `Segoe UI` / `Consolas`.
  - Optional high-precision QPC FPS Limiter (`--fps N`) for uncapped 90s/2000s apps.
  - Automatic **Crash-Watchdog** tracks rapid startup crashes in `%LOCALAPPDATA%\FastRedirect\watchdog.json` and automatically switches repeat-crashing apps into Chrome-only Safe Mode.
- **Virtual-DPI Layout + Native-DPI GPU Rendering**: Declares Per-Monitor V2 DPI awareness so swapchains and DirectWrite text rasterize at native physical monitor DPI while preserving legacy 96-DPI layouts.
- **Four Non-Exclusive Delivery Modes** (all loading `fr_runtime32.dll` / `fr_runtime64.dll`):
  1. **Suspended-Launch Injector** (`fastredirect launch`, with automatic cross-bitness `x86` ↔ `x64` routing via `fr_inject32.exe` / `fr_inject64.exe`).
  2. **Windows IFEO Debugger Integration** (`fastredirect ifeo add/remove/list`) using `DEBUG_ONLY_THIS_PROCESS` + `DebugActiveProcessStop` to avoid recursion.
  3. **Drop-in Proxy DLL Wrapper** (`fastredirect wrap` / `unwrap`) deploying a forwarding `version.dll` + runtime DLL beside the target `.exe`.
  4. **Static PE Patcher** (`fastredirect patch` / `unpatch`) appending a `.fredir` import section (`fr_runtimeXX.dll` ordinal `#1`), updating `RT_MANIFEST` for ComCtl32 v6 + Per-Monitor V2 DPI, recalculating PE checksums, guarding signed/system binaries, and keeping atomic `.exe.bak` backups.
- **UltraFind v2 (Everything SDK + NTFS MFT + USN Delta Sync + Shortcuts & Duplicates)**:
  - **VoidTools Everything Dynamic SDK Bridge** (`Everything64.dll` / `Everything32.dll` bundled): sub-50ms instant machine-wide indexing when Everything is running, falling back seamlessly to **NTFS MFT (`FSCTL_ENUM_USN_DATA`)** and multi-threaded Win32 traversal.
  - **NTFS USN Journal Live Delta Sync (`FRIDX002`)**: incrementally adds/updates/removes executables in milliseconds (`--sync` and 15-second background tray sync).
  - **Desktop/Start Menu `.lnk` Shortcut Scanner (`--shortcuts`)** and **Duplicate Executable Detector (`--duplicates`)**.
- **UltraSearch (Everything-Style Instant Query Engine)**: Sub-millisecond structured search across indexed apps supporting multi-term AND, wildcards (`*`, `?`), `-negation`, `|` OR values, `bits:16|32|64`, `kind:dos16|win16|console|legacy|modern`, `framework:vb6|mfc|ddraw|mshtml|webview2`, `score>=70`, `size>100k`, `imports:`, `status:patched|wrapped|signed|clean`, `manifest:nodpi|nocomctl`, `path:`, `--stdout` piping, and 9 built-in presets.
- **Ecosystem, Inline Companion Downloader, Live Program Watcher & Self-Updater**:
  - **Inline Companion Downloader (`fastredirect companions list|install <id|all>|remove <id>`)**: Downloads and extracts **`otvdm` (WineVDM)**, **`DOSBox-X`**, **`dgVoodoo2`**, **`Everything`**, **`MyTerms`**, and **`UltraView2`** inline into `%LOCALAPPDATA%\FastRedirect\companions\` with zero static Vista+ imports, auto-wiring paths into `fastredirect.json` (also available as one-click **Install** buttons in Studio's Diagnostics tab and via `--auto-install-companion` on `launch`).
  - **Live New-Program Watcher & Auto-Hooker (`fastredirect watch`)**: Lightweight background monitor for newly launched processes (`CreateToolhelp32Snapshot` diff) and newly installed executables (`ReadDirectoryChangesW` on `Program Files`, `%LOCALAPPDATA%\Programs`, Desktop) with `notify`, `auto-attach`, and `rules-only` modes, persistent `watch_always`/`watch_ignore` rules, and native Studio Tray balloon alerts.
  - **One-Click `dgVoodoo2` Deployer (`fastredirect dgvoodoo <exe>` / `undgvoodoo <exe>`)**: Deploys bitness-verified `DDraw.dll`, `D3DImm.dll`, `D3D8.dll`, and a clean watermark-free `dgVoodoo.conf` beside DirectDraw/D3D8 classics with automatic `.frbak` undo.
  - **UltraView2 Bridge (`fastredirect ultraview <exe>`)**: detects MSHTML/IE & WebView2 apps and deploys bitness-verified UltraView2 `WebView2Loader.dll` / `UltraViewShell.dll` loaders.
  - **MyTerms Integration (`--myterms` / `use_myterms_console`)**: optionally routes legacy Win32 console binaries into MyTerms when installed.
  - **Self-Updater (`fastredirect update [--download] [--installer]`)**: checks GitLab Releases against `FR_VERSION_STRING` and downloads matching portable/installer packages inline.
  - **StarLauncher & StarDesktop Catalog Export (`fastredirect export-catalog <out.json>`)**: exports structured JSON with direct launch commands and `fastredirect://` URIs.
  - **Cascading Explorer Context Submenu (`fastredirect shell register-menu`)**, **`fastredirect://` Custom URI Protocol (`register-uri`)**, **Modernized Desktop Shortcut Creator (`fastredirect shortcut <exe>`)** inheriting target app icons, and **Shareable `.frprofile.json` Profiles** with built-in Community Classic Presets.
- **AVX / AVX2 / FMA3 / BMI1 / BMI2 / F16C / SSE4-to-SSE CPU ISA Redirect (`--avx-redirect`)**:
  - Lets modern Windows programs (`x64` & `x86`) compiled for newer CPUs (`AVX`, `AVX2`, `FMA3`, `BMI1`, `BMI2`, `F16C`, `POPCNT`, `LZCNT`, `TZCNT`, `MOVBE`, `SSE4.1`, `SSE4.2`, `XGETBV`) run on older SSE-only processors via a zero-overhead Windows Vectored Exception Handler (`#UD` trap -> per-thread 256-bit `YMM` state + software/SSE instruction emulation, zero Vista+ static imports).
  - Modes: `auto` (arms automatically when host CPU lacks AVX/AVX2/FMA/BMI), `off`, `emulate` (`#UD` trap + `XGETBV`), and `spoof` (`--avx-spoof`, also hooks `IsProcessorFeaturePresent` & `GetEnabledXStateFeatures` so apps checking Windows CPU feature APIs don't abort at startup).
  - Static PE ISA scanner (`fastredirect inspect <exe>` & UltraSearch `isa:avx|avx2|fma|bmi|f16c|sse4`) identifies binaries using newer CPU extensions, and `fastredirect cpu-test` verifies the emulator on any machine.
- **Live Process Hot-Attach (`fastredirect attach`), GPU HUD (`--hud`), Global Hotkey (`Ctrl+Alt+F`), System Tray (`--tray`) & Multi-Select Batch Ops**.

---

## OS Capability & Fallback Matrix

Every post-XP API (`dwmapi`, `uxtheme` ordinals, `shcore`, `d3d11`, `dxgi`, `d2d1`, `dwrite`, `dcomp`, `d3d9`, `d3dcompiler`, `ConPTY`) is resolved dynamically at runtime via `fr::OsLoader`. All shipped binaries link strictly against XP-era system libraries (`KERNEL32`, `USER32`, `GDI32`, `ADVAPI32`, `SHELL32`, `COMCTL32`, `OLE32`, `msvcrt.dll`) with subsystem version `5.01` (`x86`) / `5.02` (`x64`).

| Feature | Windows 11 (22H2+) | Windows 10 (1809+) | Windows 7 / Vista | Windows XP SP3 |
| :--- | :--- | :--- | :--- | :--- |
| **GPU Backend** | DirectComposition + D2D 1.1 + DirectWrite | DirectComposition + D2D 1.1 + DirectWrite | Direct2D 1.0 + DirectWrite | Direct3D 9 / 9Ex |
| **GDI Interop** | `D3D11_RESOURCE_MISC_GDI_COMPATIBLE` + `ID2D1GdiInteropRenderTarget` | `D3D11_RESOURCE_MISC_GDI_COMPATIBLE` + `ID2D1GdiInteropRenderTarget` | `ID2D1GdiInteropRenderTarget` | `IDirect3DSurface9::GetDC()` |
| **Backdrop & Chrome** | DWM Mica / Mica Alt / Acrylic + Rounded Corners | Acrylic / Blur + Dark Titlebar | DWM BlurBehind / Custom NC | Custom Rounded Dark NC Frame |
| **Smart-Dark Shader** | HLSL PS 4.0 (D3D11) | HLSL PS 4.0 (D3D11) | CPU / D3D fallback | HLSL PS 2.0 (D3D9) + CPU fallback |
| **16-bit DOS / Win16** | DOSBox-X / otvdm delegation | DOSBox-X / otvdm delegation | Delegate (`x64`) / NTVDM (`x86`) | Native NTVDM + GPU Console |

---

## Download & Install

Prebuilt releases are published on the [GitLab Releases](https://gitlab.com/ibay770/fastredirect/-/releases) page (latest **v2.2.0** direct downloads):

- **Unified Windows Installer (`FastRedirect-Setup-v2.2.0.exe`, 4.42 MB)** — [Direct Download](https://gitlab.com/api/v4/projects/90107512/packages/generic/fastredirect/2.2.0/FastRedirect-Setup-v2.2.0.exe) (SHA-256: `fa0f3cf0607c176e4faf6b2455779379a260ca9afb0281374b37179b5aadc0ac`) — Inno Setup installer for Windows 7–11 (`x64` & `x86`). Automatically installs both `x64` and `x86` runtimes/proxies, Everything SDK & UltraView2 loaders on 64-bit Windows, with optional Desktop shortcut, CLI `PATH`, cascading Explorer right-click submenu, `fastredirect://` URI handler, and System Tray autostart.
- **Portable ZIP (`FastRedirect-Portable-v2.2.0.zip`, 5.43 MB)** — [Direct Download](https://gitlab.com/api/v4/projects/90107512/packages/generic/fastredirect/2.2.0/FastRedirect-Portable-v2.2.0.zip) (SHA-256: `a5ff7ce9c79d4e56d32dcba1a6666729b93653403d28997621363465aff97dbe`) — Zero-install archive containing both `x64` and `x86` binaries (`fastredirect.exe`, `fastredirect32.exe`, `fastredirect_ui.exe`, `fastredirect_ui32.exe`, Everything SDK & UltraView2 bridges), compatible with **Windows XP SP3 through Windows 11**.

---

## Building from Source

Requires **MinGW-w64 (MSVCRT ABI, `i686` + `x86_64`)**, **CMake 3.16+**, and **Ninja** (e.g. `w64devkit` in `C:\tools\w64devkit` plus portable `cmake` in `C:\tools\cmake` and `ninja` in `C:\tools\ninja`, all auto-detected by `build.ps1`). Building the installer also uses **Inno Setup 6 or 7** (`ISCC.exe`).

```powershell
# Build both x64 (subsystem 5.02) and x86 (subsystem 5.01) and stage into dist/
.\build.ps1 -Arch all -BuildType Release

# Run full unit test suite, XP ABI static import audit, and live GPU E2E tests
.\tests\verify_all.ps1

# Build Inno Setup unified installer + Portable ZIP + SHA256SUMS.txt into release/
.\scripts\package_release.ps1 -Version 2.3.0
```

Staged binaries in `dist/`:
- `fastredirect.exe` / `fastredirect32.exe` — CLI scanner, launcher, wrapper, PE patcher, IFEO manager, GPU console host
- `fastredirect_ui.exe` / `fastredirect_ui32.exe` — Native Win32 GUI manager (with drag-and-drop EXE support)
- `fr_runtime64.dll` / `fr_runtime32.dll` — Core in-process runtime DLL (`FR_Bootstrap @1`)
- `fr_inject64.exe` / `fr_inject32.exe` — Cross-bitness suspended-launch & IFEO injector helpers
- `proxy/x64/version.dll` & `proxy/x86/version.dll` — Drop-in forwarding proxy DLLs
- `fastredirect.json` — Default global & per-app JSON configuration

---

## Usage

### CLI

```powershell
# Display host OS tier and dynamically detected GPU/DWM/ConPTY capabilities
.\dist\fastredirect.exe info

# Scan a directory or installed applications for legacy Win32/DOS/Console binaries
.\dist\fastredirect.exe scan "C:\LegacyApps"
.\dist\fastredirect.exe scan --installed --json

# UltraFind v2: Everything SDK / NTFS MFT indexing, live USN delta sync, shortcuts & duplicates
.\dist\fastredirect.exe ultrafind --best
.\dist\fastredirect.exe ultrafind --sync
.\dist\fastredirect.exe ultrafind --shortcuts
.\dist\fastredirect.exe ultrafind --duplicates
.\dist\fastredirect.exe ultrafind --running

# UltraSearch: sub-millisecond structured query (table, JSON, or --stdout for scripting)
.\dist\fastredirect.exe ultrasearch "kind:legacy bits:32 score>=70 imports:gdi32 -signed"
.\dist\fastredirect.exe ultrasearch "framework:mshtml|webview2" --stdout

# Launch with Lotus-style UI Zoom, Font Scale, Resizable Dialogs, Modern Fonts & HUD
.\dist\fastredirect.exe launch .\dist\samples\legacy_gdi_app32.exe --ui-scale 1.35 --font-scale 1.20 --modern-fonts --resizable-dialogs --hud

# Run a newer AVX/AVX2/FMA3/BMI2 program on an older SSE-only processor
.\dist\fastredirect.exe inspect .\dist\samples\avx2_sample_app64.exe
.\dist\fastredirect.exe launch .\dist\samples\avx2_sample_app64.exe --avx-redirect spoof --wait
.\dist\fastredirect.exe cpu-test
.\dist\fastredirect.exe ultrasearch "isa:avx2|fma"

# Try FastRedirect on-the-fly on an active or running window, then lock it in permanently!
.\dist\fastredirect.exe try --active --ui-scale 1.35 --modern-fonts --resizable-dialogs
.\dist\fastredirect.exe make-permanent "C:\Lotus\123\123w.exe" --method proxy

# Open the compact Taskbar Watcher Flyout directly above the system tray (or press Ctrl+Alt+W / Ctrl+Alt+H)
.\dist\fastredirect_ui.exe --flyout

# Inline Companion Downloader (otvdm, dosbox, dgvoodoo2, everything, myterms, ultraview2)
.\dist\fastredirect.exe companions list
.\dist\fastredirect.exe companions install otvdm
.\dist\fastredirect.exe companions install dgvoodoo2

# Live New-Program Watcher & Auto-Hooker (process launches + new install folder monitoring)
.\dist\fastredirect.exe watch --mode notify --min-score 60
.\dist\fastredirect.exe watch --mode auto-attach --min-score 70
.\dist\fastredirect.exe watch always oldapp.exe
.\dist\fastredirect.exe watch ignore noisytool.exe

# Companion, dgVoodoo2, Updater & Windows Shell Integrations
.\dist\fastredirect.exe ultraview "C:\LegacyApps\OldBrowserApp.exe"
.\dist\fastredirect.exe dgvoodoo "C:\LegacyGames\ClassicDDraw.exe"
.\dist\fastredirect.exe undgvoodoo "C:\LegacyGames\ClassicDDraw.exe"
.\dist\fastredirect.exe update
.\dist\fastredirect.exe shortcut "C:\LegacyApps\OldApp.exe"
.\dist\fastredirect.exe export-catalog "starlauncher_catalog.json"
.\dist\fastredirect.exe shell register-menu
.\dist\fastredirect.exe shell register-uri
.\dist\fastredirect.exe profile export OldApp.exe OldApp.frprofile.json
.\dist\fastredirect.exe watchdog reset

# Hot-attach live to an already-running legacy app (auto-routes x86/x64 & retro-styles open windows)
.\dist\fastredirect.exe attach legacy_gdi_app32.exe

# Start FastRedirect Studio in System Tray mode (press Ctrl+Alt+F anytime for UltraSearch)
.\dist\fastredirect_ui.exe --tray

# Force the XP Direct3D 9 backend + custom dark non-client chrome on any OS
.\dist\fastredirect.exe launch .\dist\samples\hardcoded_white_app32.exe --backend d3d9 --force-xp-chrome

# Run a legacy Win32 console app in the GPU Console Renderer
.\dist\fastredirect.exe console .\dist\samples\legacy_console_app32.exe

# Deploy / remove drop-in version.dll proxy beside an executable
.\dist\fastredirect.exe wrap "C:\LegacyApps\OldApp.exe"
.\dist\fastredirect.exe unwrap "C:\LegacyApps\OldApp.exe"

# Statically patch / unpatch an unsigned PE executable (creates .exe.bak automatically)
.\dist\fastredirect.exe patch "C:\LegacyApps\OldApp.exe"
.\dist\fastredirect.exe unpatch "C:\LegacyApps\OldApp.exe"

# Register transparent IFEO debugger hooking (requires Administrator)
.\dist\fastredirect.exe ifeo add OldApp.exe
.\dist\fastredirect.exe ifeo list
.\dist\fastredirect.exe ifeo remove OldApp.exe
```

### Native Win32 GUI Manager (`FastRedirect Studio`)

<p align="center">
  <img src="assets/gui_preview.png" alt="FastRedirect Studio GUI" width="820" /><br/>
  <img src="assets/ultrasearch_preview.png" alt="FastRedirect Studio — UltraFind & UltraSearch" width="820" /><br/>
  <img src="assets/diagnostics_preview.png" alt="FastRedirect Studio — Capabilities & Companion Integrations" width="820" />
</p>

Launch `dist\fastredirect_ui.exe` (or `dist\fastredirect_ui32.exe` on 32-bit Windows/XP) to scan folders or installed apps asynchronously, drag-and-drop legacy `.exe` files, inspect PE/MZ/NE headers and legacy scores live, edit `fastredirect.json` profiles, manage IFEO auto-hooks, and launch, wrap, or patch with one click.

> **Safety Bypass**: Hold `Shift` while launching any wrapped or patched application to bypass FastRedirect cleanly for that run. System directories (`System32`, `SysWOW64`, `WinSxS`, `WindowsApps`), critical Windows processes, and known anti-cheat binaries are excluded automatically.

---

## Configuration (`fastredirect.json`)

```json
{
  "version": 1,
  "allow_shift_bypass": true,
  "dosbox_path": "C:\\DOSBox-X\\dosbox-x.exe",
  "otvdm_path": "C:\\otvdm\\otvdmw.exe",
  "defaults": {
    "enabled": true,
    "backend": "auto",
    "backdrop": "mica",
    "smart_dark": "syscolor_and_shader",
    "dpi_mode": "virtual_dpi_gpu",
    "dark_titlebar": true,
    "rounded_corners": true,
    "force_xp_chrome": false,
    "smart_dark_strength": 0.85,
    "smart_dark_threshold": 0.72
  },
  "apps": {
    "oldapp.exe": {
      "backend": "d3d9",
      "force_xp_chrome": true
    }
  }
}
```

---

## What's New in v2.3.0

- **AVX / AVX2 / FMA3 / BMI1 / BMI2 / F16C / SSE4-to-SSE CPU ISA Redirect (`CpuIsaRedirect`)**: Added a zero-overhead Windows Vectored Exception Handler (`#UD` trap → per-thread 256-bit `YMM` state + software/SSE instruction emulator) so modern `x64` and `x86` executables compiled for newer CPUs (`AVX`, `AVX2`, `FMA3`, `BMI1/2`, `F16C`, `POPCNT`, `LZCNT`, `TZCNT`, `MOVBE`, `SSE4.1/4.2`, `XGETBV`) can run on older SSE-only processors with zero Vista+ static imports.
- **CPU Feature API Spoofing (`--avx-redirect spoof` / `--avx-spoof`)**: Optional MinHook detours for `IsProcessorFeaturePresent` and `GetEnabledXStateFeatures` so apps checking Windows CPU feature APIs proceed cleanly into the AVX-to-SSE translator instead of aborting at startup.
- **Static PE ISA Scanner, UltraSearch `isa:` Filter, `cpu-test` & Studio UI**: Added executable-section AVX/AVX2/FMA/BMI/F16C/SSE4 detection to `fastredirect inspect` and `ultrasearch "isa:avx2|fma"`, a built-in `fastredirect cpu-test` self-test command, `AVX/AVX2 -> SSE` config selector and Host CPU ISA diagnostics in FastRedirect Studio, and `avx2_sample_app32/64.exe` verification samples.

### v2.2.0

- **Lotus-Style UI & Font Resizer (`LayoutEngine`)**: Added `--ui-scale` (arbitrary GPU zoom + automatic client mouse-coordinate remapping for custom canvases like Lotus 1-2-3 grids), `--font-scale` (`CreateFontIndirectW/A` + DirectWrite height multiplier), `--resizable-dialogs` (adds `WS_THICKFRAME | WS_MAXIMIZEBOX` to fixed dialogs with smart bottom-right button anchoring, listbox/edit stretching, and proportional control/font scaling), live Tweaker controls (`[9]` UI Scale, `[0]` Font Scale, `[R]` Resizable Dialogs), and built-in `lotus123` & `lotus_suite` Community Presets.
- **Taskbar Watcher Flyout (`--flyout` / `Ctrl+Alt+W`) & Active-Window Live Hook (`Ctrl+Alt+H`)**: Added an optional dark Fluent taskbar flyout popup in FastRedirect Studio listing live open windows with legacy scores, quick `UI Scale` / `Modern Fonts` / `Resize Dialogs` toggles, one-click **Try Live Hook**, and **Make Permanent** (`Proxy`, `PE Patch`, `Always Auto-Hook`, `Undo/Revert`).
- **Try-Then-Make-Permanent CLI & Tweaker**: Added `fastredirect try <pid|app.exe|--active>`, `fastredirect make-permanent <exe> [--method proxy|patch|ifeo|watch]`, and **`[P]` Make Permanent** inside the `Ctrl+Shift+F12` Live Tweaker.

### v2.1.0

- **Inline Companion Downloader & Manager**: Added `fastredirect companions list | install <otvdm|dosbox|dgvoodoo2|everything|myterms|ultraview2|all> | remove <id>`, `--auto-install-companion` on 16-bit `launch`, and one-click **Install** buttons in FastRedirect Studio's Diagnostics tab using XP-safe dynamic `winhttp.dll`/`urlmon.dll` downloads and native ZIP extraction into `%LOCALAPPDATA%\FastRedirect\companions\`.
- **Live New-Program Watcher & Auto-Hooker**: Added `fastredirect watch` (`--mode notify|auto-attach|rules-only`, `watch always/ignore/list`) and Studio Tray background monitoring (`CreateToolhelp32Snapshot` process watcher + `ReadDirectoryChangesW` install-folder watcher with native tray balloon alerts).
- **One-Click `dgVoodoo2` Bridge Deployer**: Added `fastredirect dgvoodoo <exe>` / `undgvoodoo <exe>` and Studio right-click menu action to deploy bitness-verified `DDraw.dll` / `D3DImm.dll` / `D3D8.dll` + clean watermark-free `dgVoodoo.conf` with `.frbak` undo.
- **Legacy Font Modernizer & Live A/B Bypass (`Ctrl+Shift+F11`)**: Added `CreateFontIndirectW/A` + DirectWrite font substitution (`MS Sans Serif` / `MS Shell Dlg` / `Tahoma` / `System` → `Segoe UI`, `Fixedsys` / `Terminal` → `Consolas`) via `--modern-fonts` or Live Tweaker `[7]`, plus instant `Ctrl+Shift+F11` Original vs. Modernized A/B comparison toggle (`[8]`).
- **GitLab Self-Updater**: Added `fastredirect update [--download] [--installer]` and Diagnostics **Check Updates** button with SemVer comparison against GitLab Releases.

### v2.0.2

- **User Config Persistence Fix**: `GlobalConfig::load_for_current_process()` now loads `%LOCALAPPDATA%\FastRedirect\fastredirect.json` (saved by the Live Tweaker `[S]` key and `fastredirect profile import`) while preserving `FR_CONFIG_PATH` and per-app config precedence; FastRedirect Studio also falls back to `%LOCALAPPDATA%\FastRedirect\fastredirect.json` when installed in a read-only directory.
- **Strict Bitness Matching for UltraView2 Bridge**: `fastredirect ultraview <exe>` now verifies PE architecture (`32-bit` vs `64-bit`) for every candidate DLL before copying so 64-bit `WebView2Loader.dll` is never copied beside 32-bit executables, and recognizes UltraView2 CEF/Runtime installations (`libcef.dll` / `UltraViewRuntime.exe`).
- **StarInstaller Ecosystem Auto-Discovery**: Automatically detects `otvdm` (`StarInstaller\WineVDM\otvdmw.exe`) and `dgVoodoo2` (`StarInstaller\XPGameFixes\dgVoodoo2`) in both `info` diagnostics and 16-bit Win16 delegation.
- **Portable Build & Verification Scripts**: `build.ps1` auto-discovers `w64devkit`, `CMake`, and `Ninja` under `C:\tools`, `verify_all.ps1` resolves `objdump.exe` dynamically and validates 32-bit UltraView2 bitness safety, and all CLI/catalog/installer/packaging version strings are unified under `v2.0.2`.

---

## License

MIT License. Includes vendored [MinHook](https://github.com/TsudaKageyu/minhook) (BSD 2-Clause).

<!-- latest-release:start -->
## Latest release: FastRedirect v2.2.0

Released 2026-12-22. [Release notes](https://gitlab.com/ibay770/fastredirect/-/releases/v2.2.0)

Downloads:
- [version-x86.dll (32-bit x86 Proxy)](https://gitlab.com/api/v4/projects/90107512/packages/generic/fastredirect/2.2.0/version-x86.dll)
- [fr_inject32.exe (32-bit x86 Injector)](https://gitlab.com/api/v4/projects/90107512/packages/generic/fastredirect/2.2.0/fr_inject32.exe)
- [fr_runtime32.dll (32-bit x86 Runtime)](https://gitlab.com/api/v4/projects/90107512/packages/generic/fastredirect/2.2.0/fr_runtime32.dll)
- [fastredirect_ui32.exe (32-bit x86 Studio GUI)](https://gitlab.com/api/v4/projects/90107512/packages/generic/fastredirect/2.2.0/fastredirect_ui32.exe)
- [fastredirect32.exe (32-bit x86 CLI)](https://gitlab.com/api/v4/projects/90107512/packages/generic/fastredirect/2.2.0/fastredirect32.exe)
- [version.dll (64-bit x64 Proxy)](https://gitlab.com/api/v4/projects/90107512/packages/generic/fastredirect/2.2.0/version.dll)
- [fr_inject64.exe (64-bit x64 Injector)](https://gitlab.com/api/v4/projects/90107512/packages/generic/fastredirect/2.2.0/fr_inject64.exe)
- [fr_runtime64.dll (64-bit x64 Runtime)](https://gitlab.com/api/v4/projects/90107512/packages/generic/fastredirect/2.2.0/fr_runtime64.dll)
- [fastredirect_ui.exe (64-bit x64 Studio GUI)](https://gitlab.com/api/v4/projects/90107512/packages/generic/fastredirect/2.2.0/fastredirect_ui.exe)
- [fastredirect.exe (64-bit x64 CLI)](https://gitlab.com/api/v4/projects/90107512/packages/generic/fastredirect/2.2.0/fastredirect.exe)
- [SHA256SUMS.txt](https://gitlab.com/api/v4/projects/90107512/packages/generic/fastredirect/2.2.0/SHA256SUMS.txt)
- [FastRedirect-Portable-v2.2.0.zip (Portable ZIP, XP SP3–Win11, x64 + x86)](https://gitlab.com/api/v4/projects/90107512/packages/generic/fastredirect/2.2.0/FastRedirect-Portable-v2.2.0.zip)
- [FastRedirect-Setup-v2.2.0.exe (Unified Inno Setup installer, x64 + x86)](https://gitlab.com/api/v4/projects/90107512/packages/generic/fastredirect/2.2.0/FastRedirect-Setup-v2.2.0.exe)

<!-- latest-release:end -->
