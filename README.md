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

- **Tiered GDI-to-GPU Translation**: Intercepts core Win32 GDI/USER32 rendering (`BeginPaint`/`EndPaint`, `FillRect`, `Rectangle`, `RoundRect`, `Ellipse`, `LineTo`, `ExtTextOutW`, `DrawTextW`, `BitBlt`/`StretchBlt`) with shared GDI-interop surfaces so unhooked GDI calls and native child controls (`BUTTON`, `EDIT`, `LISTBOX`) stay visible and responsive.
- **Full Smart-Dark & Modern Styling Pipeline**:
  - **Windows 11**: DWM Mica / Mica Alt / Acrylic (`DWMWA_SYSTEMBACKDROP_TYPE`), Dark Titlebar (`DWMWA_USE_IMMERSIVE_DARK_MODE`), Rounded Corners, and `uxtheme.dll` dark scrollbars/menus (`DarkMode_Explorer`).
  - **Windows 10**: Acrylic/Blur composition (`SetWindowCompositionAttribute`), Dark Titlebar, and dark `uxtheme` controls.
  - **Windows 7 / Vista**: DWM BlurBehind (`DwmEnableBlurBehindWindow`) + dark control theming.
  - **Windows XP SP3 (or `--force-xp-chrome` on any OS)**: Custom rounded dark non-client frame (`WM_NCCALCSIZE` / `WM_NCPAINT` / `WM_NCHITTEST`) with Win11-style caption buttons.
  - **Client-Area Dark Mode**: `GetSysColor` / `GetSysColorBrush` / `WM_CTLCOLOR*` remapping plus an embedded **HLSL Smart-Dark Luminance Shader** (PS 4.0 on D3D11, PS 2.0 on D3D9, with CPU fallback) for apps that hardcode literal `RGB(255,255,255)`.
- **Virtual-DPI Layout + Native-DPI GPU Rendering**: Declares Per-Monitor V2 DPI awareness so swapchains and DirectWrite text rasterize at native physical monitor DPI while preserving legacy 96-DPI layouts.
- **Four Non-Exclusive Delivery Modes** (all loading `fr_runtime32.dll` / `fr_runtime64.dll`):
  1. **Suspended-Launch Injector** (`fastredirect launch`, with automatic cross-bitness `x86` ↔ `x64` routing via `fr_inject32.exe` / `fr_inject64.exe`).
  2. **Windows IFEO Debugger Integration** (`fastredirect ifeo add/remove/list`) using `DEBUG_ONLY_THIS_PROCESS` + `DebugActiveProcessStop` to avoid recursion.
  3. **Drop-in Proxy DLL Wrapper** (`fastredirect wrap` / `unwrap`) deploying a forwarding `version.dll` + runtime DLL beside the target `.exe`.
  4. **Static PE Patcher** (`fastredirect patch` / `unpatch`) appending a `.fredir` import section (`fr_runtimeXX.dll` ordinal `#1`), updating `RT_MANIFEST` for ComCtl32 v6 + Per-Monitor V2 DPI, recalculating PE checksums, guarding signed/system binaries, and keeping atomic `.exe.bak` backups.
- **Legacy Console GPU Renderer & 16-bit DOS/Win16 Delegation**: Renders Win32 console streams in a modern GPU window with ANSI color support and delegates 16-bit `MZ` (DOS) / `NE` (Win16) binaries to DOSBox-X / otvdm on 64-bit Windows (styling their host windows) or native NTVDM on 32-bit XP.
- **UltraFind (NTFS MFT + Parallel Multi-Threaded Drive Indexer)**: Enumerates whole NTFS volumes directly via `FSCTL_ENUM_USN_DATA` (`MFT_ENUM_DATA_V0`, compatible from XP through Win11) with automatic multi-threaded Win32 directory fallback, live running-process discovery (`--running`), and a fast `FRIDX001` binary index cache.
- **UltraSearch (Everything-Style Instant Query Engine)**: Sub-millisecond structured search across indexed apps supporting multi-term AND, wildcards (`*`, `?`), `-negation`, `|` OR values, `bits:16|32|64`, `kind:dos16|win16|console|legacy|modern`, `score>=70`, `size>100k`, `imports:gdi32|ddraw|msvbvm60`, `status:patched|wrapped|signed|clean`, `manifest:nodpi|nocomctl`, `path:`, and 8 built-in presets.
- **Live GPU HUD Overlay (`--hud` / `FR_HUD=1`)**: Optional corner overlay displaying the active GPU backend, DPI scale, and frame counter.
- **Curated Framework Presets**: Auto-detects `VB6` (`msvbvm60.dll`), `MFC` (`mfc42.dll`), `DirectDraw/D3D8` (`ddraw.dll`), `Delphi/VCL`, `Legacy Qt`, `Tcl/Tk`, and `.NET WinForms` (searchable via `framework:vb6|mfc|ddraw`) and applies safe, tuned defaults automatically.
- **Live Process Hot-Attach (`fastredirect attach <pid|app.exe>`)**: Cross-bitness (`x64` ↔ `x86`) hot-injection into already-running legacy apps with automatic `EnumWindows` retro-styling of open windows.
- **Global Hotkey (`Ctrl+Alt+F`), System Tray (`--tray`) & Bulk Batch Operations**: Summon UltraSearch from anywhere on Windows, run in the system tray, and multi-select (`Ctrl+A` / `Ctrl+Click`) to batch deploy proxies, patch, or unpatch multiple legacy apps in one step.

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

Prebuilt releases are published on the [GitLab Releases](https://gitlab.com/ibay770/fastredirect/-/releases) page (latest **v1.2.0** direct downloads):

- **Unified Windows Installer (`FastRedirect-Setup-v1.2.0.exe`, 3.53 MB)** — [Direct Download](https://gitlab.com/-/project/90107512/uploads/f32b57a9913c832cb022d46150f35a40/FastRedirect-Setup-v1.2.0.exe) (SHA-256: `5929dc27cab903b8ccc45cb26befb5fd9f639dac26045095420ccc90de597914`) — Inno Setup installer for Windows 7–11 (`x64` & `x86`). Automatically installs both `x64` and `x86` runtimes/proxies on 64-bit Windows, with optional Desktop shortcut, CLI `PATH` registration, and `"Launch with FastRedirect"` Explorer right-click menu for `.exe` files.
- **Portable ZIP (`FastRedirect-Portable-v1.2.0.zip`, 3.83 MB)** — [Direct Download](https://gitlab.com/-/project/90107512/uploads/7a2b1497c93d7c95f2c3cf32976b150d/FastRedirect-Portable-v1.2.0.zip) (SHA-256: `2e1b4375d6f211f6f3f55a0f643e6e98c61d8adf81d603ce2d83f763ce427bda`) — Zero-install archive containing both `x64` and `x86` binaries (`fastredirect.exe`, `fastredirect32.exe`, `fastredirect_ui.exe`, `fastredirect_ui32.exe`), compatible with **Windows XP SP3 through Windows 11**.

---

## Building from Source

Requires **MinGW-w64 (MSVCRT ABI, `i686` + `x86_64`)**, **CMake 3.16+**, and **Ninja** (e.g. `w64devkit`). Building the installer also uses **Inno Setup 6 or 7** (`ISCC.exe`).

```powershell
# Build both x64 (subsystem 5.02) and x86 (subsystem 5.01) and stage into dist/
.\build.ps1 -Arch all -BuildType Release

# Run full unit test suite, XP ABI static import audit, and live GPU E2E tests
.\tests\verify_all.ps1

# Build Inno Setup unified installer + Portable ZIP + SHA256SUMS.txt into release/
.\scripts\package_release.ps1 -Version 1.0.0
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

# UltraFind: whole-drive NTFS MFT (or parallel fallback) indexing + running processes
.\dist\fastredirect.exe ultrafind C:\
.\dist\fastredirect.exe ultrafind --running

# UltraSearch: sub-millisecond structured query against the cached UltraFind index
.\dist\fastredirect.exe ultrasearch "kind:legacy bits:32 score>=70 imports:gdi32 -signed"
.\dist\fastredirect.exe ultrasearch "imports:msvbvm60|mfc42|ddraw" --json

# Inspect a single binary (PE32/PE32+/MZ/NE headers, manifest, imports, legacy score)
.\dist\fastredirect.exe inspect .\dist\samples\legacy_gdi_app32.exe

# Launch a legacy app with modern GPU rendering, Win11 Mica styling & optional live GPU HUD
.\dist\fastredirect.exe launch .\dist\samples\legacy_gdi_app32.exe --backend dcomp --backdrop mica --hud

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
  <img src="assets/ultrasearch_preview.png" alt="FastRedirect Studio — UltraFind & UltraSearch" width="820" />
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

## License

MIT License. Includes vendored [MinHook](https://github.com/TsudaKageyu/minhook) (BSD 2-Clause).
