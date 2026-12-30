// Win32 API Hooking Layer for FastRedirect Runtime (fr_runtime32.dll / fr_runtime64.dll)
// Uses vendored MinHook inline trampolines + per-window subclassing with strict re-entrancy guard.

#include "fastredirect/common.h"
#include "fastredirect/config.h"
#include "fastredirect/cpu_isa_redirect.h"
#include "fastredirect/dpi_mapper.h"
#include "fastredirect/gdi_translator.h"
#include "fastredirect/layout_engine.h"
#include "fastredirect/os_loader.h"
#include "fastredirect/theme_engine.h"
#include <MinHook.h>
#include <unordered_map>

namespace fr {

namespace {

// Thread-local re-entrancy guard: any internal GDI/USER32 call made by our hooks/backends
// passes straight through to the original Win32 function.
thread_local int t_hook_depth = 0;

struct HookGuard {
    HookGuard() { ++t_hook_depth; }
    ~HookGuard() { --t_hook_depth; }
};

AppProfile g_profile;
bool g_hooks_installed = false;

Mutex g_sub_mutex;
std::unordered_map<HWND, WNDPROC> g_orig_wndprocs;

// Original function trampolines
using PfnCreateWindowExW = HWND(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
using PfnCreateWindowExA = HWND(WINAPI*)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
using PfnDestroyWindow   = BOOL(WINAPI*)(HWND);
using PfnBeginPaint      = HDC(WINAPI*)(HWND, LPPAINTSTRUCT);
using PfnEndPaint        = BOOL(WINAPI*)(HWND, const PAINTSTRUCT*);
using PfnGetSysColor     = DWORD(WINAPI*)(int);
using PfnGetSysColorBrush = HBRUSH(WINAPI*)(int);
using PfnFillRect        = int(WINAPI*)(HDC, const RECT*, HBRUSH);
using PfnRectangle       = BOOL(WINAPI*)(HDC, int, int, int, int);
using PfnRoundRect       = BOOL(WINAPI*)(HDC, int, int, int, int, int, int);
using PfnEllipse         = BOOL(WINAPI*)(HDC, int, int, int, int);
using PfnLineTo          = BOOL(WINAPI*)(HDC, int, int);
using PfnExtTextOutW     = BOOL(WINAPI*)(HDC, int, int, UINT, const RECT*, LPCWSTR, UINT, const INT*);
using PfnDrawTextW       = int(WINAPI*)(HDC, LPCWSTR, int, LPRECT, UINT);
using PfnBitBlt          = BOOL(WINAPI*)(HDC, int, int, int, int, HDC, int, int, DWORD);
using PfnStretchBlt      = BOOL(WINAPI*)(HDC, int, int, int, int, HDC, int, int, int, int, DWORD);
using PfnCreateCompatibleDC = HDC(WINAPI*)(HDC);
using PfnDeleteDC        = BOOL(WINAPI*)(HDC);
using PfnCreateFontIndirectW = HFONT(WINAPI*)(const LOGFONTW*);
using PfnCreateFontIndirectA = HFONT(WINAPI*)(const LOGFONTA*);

PfnCreateWindowExW  orig_CreateWindowExW = nullptr;
PfnCreateWindowExA  orig_CreateWindowExA = nullptr;
PfnDestroyWindow    orig_DestroyWindow = nullptr;
PfnBeginPaint       orig_BeginPaint = nullptr;
PfnEndPaint         orig_EndPaint = nullptr;
PfnGetSysColor      orig_GetSysColor = nullptr;
PfnGetSysColorBrush orig_GetSysColorBrush = nullptr;
PfnFillRect         orig_FillRect = nullptr;
PfnRectangle        orig_Rectangle = nullptr;
PfnRoundRect        orig_RoundRect = nullptr;
PfnEllipse          orig_Ellipse = nullptr;
PfnLineTo           orig_LineTo = nullptr;
PfnExtTextOutW      orig_ExtTextOutW = nullptr;
PfnDrawTextW        orig_DrawTextW = nullptr;
PfnBitBlt           orig_BitBlt = nullptr;
PfnStretchBlt       orig_StretchBlt = nullptr;
PfnCreateCompatibleDC orig_CreateCompatibleDC = nullptr;
PfnDeleteDC         orig_DeleteDC = nullptr;
PfnCreateFontIndirectW orig_CreateFontIndirectW = nullptr;
PfnCreateFontIndirectA orig_CreateFontIndirectA = nullptr;

static constexpr UINT FR_WM_DPICHANGED = 0x02E0;

LRESULT CALLBACK fr_subclass_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    WNDPROC orig = nullptr;
    {
        LockGuard lk(g_sub_mutex);
        auto it = g_orig_wndprocs.find(hwnd);
        if (it != g_orig_wndprocs.end()) orig = it->second;
    }

    if (t_hook_depth == 0) {
        HookGuard guard;
        LRESULT out = 0;

        // 1. Live In-App Tweaker Hotkey (Ctrl+Shift+F12), Live A/B Bypass (Ctrl+Shift+F11) & Tweaker navigation
        if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
            if (wp == VK_F12 && (GetKeyState(VK_CONTROL) & 0x8000) && (GetKeyState(VK_SHIFT) & 0x8000)) {
                GdiTranslator::instance().toggle_tweaker();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (wp == VK_F11 && (GetKeyState(VK_CONTROL) & 0x8000) && (GetKeyState(VK_SHIFT) & 0x8000)) {
                bool bypassed = GdiTranslator::instance().toggle_live_bypass();
                log_msg(LogLevel::Info, "hooks", "Live A/B Bypass toggled: %s",
                        bypassed ? "ORIGINAL (bypassed)" : "MODERNIZED");
                RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN | RDW_ERASE);
                return 0;
            }
            if (GdiTranslator::instance().is_tweaker_visible()) {
                if (GdiTranslator::instance().handle_tweaker_key(wp, hwnd, g_profile)) {
                    return 0;
                }
            }
        }

        // 2. Custom XP Non-Client Chrome (active on WinXP or --force-xp-chrome)
        if (!GdiTranslator::instance().is_live_bypass() &&
            ThemeEngine::instance().handle_xp_nc_message(hwnd, msg, wp, lp, g_profile, out)) {
            return out;
        }

        // 2. Dark Mode Child Control colors (WM_CTLCOLOR*)
        if (!GdiTranslator::instance().is_live_bypass() &&
            msg >= WM_CTLCOLORMSGBOX && msg <= WM_CTLCOLORSTATIC) {
            if (ThemeEngine::instance().handle_ctlcolor(msg, reinterpret_cast<HDC>(wp),
                                                        reinterpret_cast<HWND>(lp), g_profile, out)) {
                return out;
            }
        }

        // 3. Per-Monitor DPI Change
        if (msg == FR_WM_DPICHANGED) {
            UINT new_dpi = HIWORD(wp);
            const RECT* suggested = reinterpret_cast<const RECT*>(lp);
            DpiMapper::instance().on_dpi_changed(hwnd, new_dpi, suggested, g_profile);
            RECT cr = {};
            GetClientRect(hwnd, &cr);
            auto st = DpiMapper::instance().get_window_dpi(hwnd, g_profile);
            float eff_scale = (st.virtual_dpi_active ? st.scale : 1.0f) * g_profile.ui_scale;
            GdiTranslator::instance().on_window_resized(
                hwnd, static_cast<uint32_t>(cr.right - cr.left),
                static_cast<uint32_t>(cr.bottom - cr.top),
                eff_scale);
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }

        // 4. Resize GPU Swapchain & Reflow Dialog/Child Controls on WM_SIZE
        if (msg == WM_SIZE && wp != SIZE_MINIMIZED) {
            uint32_t pw = LOWORD(lp);
            uint32_t ph = HIWORD(lp);
            auto st = DpiMapper::instance().get_window_dpi(hwnd, g_profile);
            float eff_scale = (st.virtual_dpi_active ? st.scale : 1.0f) * g_profile.ui_scale;
            GdiTranslator::instance().on_window_resized(hwnd, pw, ph, eff_scale);
            if (!GdiTranslator::instance().is_live_bypass()) {
                LayoutEngine::instance().on_size(hwnd, static_cast<int>(pw), static_cast<int>(ph), g_profile);
            }
        }

        // 4b. Remap Mouse Coordinates when ui_scale != 1.0 (for custom canvases like Lotus 1-2-3 grids)
        if (!GdiTranslator::instance().is_live_bypass()) {
            LayoutEngine::remap_mouse_lparam(msg, lp, g_profile.ui_scale);
        }

        // 5. Cleanup on WM_NCDESTROY
        if (msg == WM_NCDESTROY) {
            GdiTranslator::instance().on_window_destroyed(hwnd);
            LayoutEngine::instance().remove_window(hwnd);
            DpiMapper::instance().remove_window(hwnd);
            LockGuard lk(g_sub_mutex);
            g_orig_wndprocs.erase(hwnd);
        }
    }

    if (orig) return CallWindowProcW(orig, hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void attach_window(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    HookGuard guard;

    ThemeEngine::instance().apply_to_window(hwnd, g_profile);

    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    if (!(style & WS_CHILD)) {
        // Ensure child controls are never erased by parent GPU visual
        SetWindowLongPtrW(hwnd, GWL_STYLE, style | WS_CLIPCHILDREN);
        GdiTranslator::instance().on_window_created(hwnd);
        LayoutEngine::instance().attach_window(hwnd, g_profile);

        LockGuard lk(g_sub_mutex);
        if (g_orig_wndprocs.find(hwnd) == g_orig_wndprocs.end()) {
            WNDPROC prev = reinterpret_cast<WNDPROC>(
                SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&fr_subclass_proc)));
            if (prev && prev != &fr_subclass_proc) {
                g_orig_wndprocs[hwnd] = prev;
            }
        }
    }
}

HWND WINAPI hook_CreateWindowExW(DWORD ex, LPCWSTR cls, LPCWSTR name, DWORD style,
                                 int x, int y, int w, int h, HWND parent, HMENU menu,
                                 HINSTANCE inst, LPVOID param) {
    HWND hwnd = orig_CreateWindowExW(ex, cls, name, style, x, y, w, h, parent, menu, inst, param);
    if (hwnd && t_hook_depth == 0) {
        attach_window(hwnd);
    }
    return hwnd;
}

HWND WINAPI hook_CreateWindowExA(DWORD ex, LPCSTR cls, LPCSTR name, DWORD style,
                                 int x, int y, int w, int h, HWND parent, HMENU menu,
                                 HINSTANCE inst, LPVOID param) {
    HWND hwnd = orig_CreateWindowExA(ex, cls, name, style, x, y, w, h, parent, menu, inst, param);
    if (hwnd && t_hook_depth == 0) {
        attach_window(hwnd);
    }
    return hwnd;
}

BOOL WINAPI hook_DestroyWindow(HWND hwnd) {
    if (t_hook_depth == 0 && hwnd) {
        HookGuard guard;
        GdiTranslator::instance().on_window_destroyed(hwnd);
        DpiMapper::instance().remove_window(hwnd);
    }
    return orig_DestroyWindow(hwnd);
}

HDC WINAPI hook_BeginPaint(HWND hwnd, LPPAINTSTRUCT ps) {
    HDC hdc = orig_BeginPaint(hwnd, ps);
    if (hdc && ps && t_hook_depth == 0) {
        HookGuard guard;
        GdiTranslator::instance().on_begin_paint(hwnd, hdc, *ps);
    }
    return hdc;
}

BOOL WINAPI hook_EndPaint(HWND hwnd, const PAINTSTRUCT* ps) {
    if (ps && t_hook_depth == 0) {
        HookGuard guard;
        GdiTranslator::instance().on_end_paint(hwnd, *ps);
    }
    return orig_EndPaint(hwnd, ps);
}

DWORD WINAPI hook_GetSysColor(int nIndex) {
    DWORD orig = orig_GetSysColor(nIndex);
    if (t_hook_depth == 0 && !GdiTranslator::instance().is_live_bypass() &&
        ThemeEngine::instance().should_remap_syscolors(g_profile)) {
        return ThemeEngine::instance().remap_sys_color(nIndex, orig);
    }
    return orig;
}

HBRUSH WINAPI hook_GetSysColorBrush(int nIndex) {
    if (t_hook_depth == 0 && !GdiTranslator::instance().is_live_bypass() &&
        ThemeEngine::instance().should_remap_syscolors(g_profile)) {
        HookGuard guard;
        if (HBRUSH br = ThemeEngine::instance().get_dark_sys_brush(nIndex)) {
            return br;
        }
    }
    return orig_GetSysColorBrush(nIndex);
}

int WINAPI hook_FillRect(HDC hdc, const RECT* rc, HBRUSH br) {
    if (t_hook_depth == 0) {
        HookGuard guard;
        if (GdiTranslator::instance().translate_fill_rect(hdc, rc, br)) {
            return 1;
        }
    }
    return orig_FillRect(hdc, rc, br);
}

BOOL WINAPI hook_Rectangle(HDC hdc, int l, int t, int r, int b) {
    if (t_hook_depth == 0) {
        HookGuard guard;
        if (GdiTranslator::instance().translate_rectangle(hdc, l, t, r, b)) return TRUE;
    }
    return orig_Rectangle(hdc, l, t, r, b);
}

BOOL WINAPI hook_RoundRect(HDC hdc, int l, int t, int r, int b, int w, int h) {
    if (t_hook_depth == 0) {
        HookGuard guard;
        if (GdiTranslator::instance().translate_round_rect(hdc, l, t, r, b, w, h)) return TRUE;
    }
    return orig_RoundRect(hdc, l, t, r, b, w, h);
}

BOOL WINAPI hook_Ellipse(HDC hdc, int l, int t, int r, int b) {
    if (t_hook_depth == 0) {
        HookGuard guard;
        if (GdiTranslator::instance().translate_ellipse(hdc, l, t, r, b)) return TRUE;
    }
    return orig_Ellipse(hdc, l, t, r, b);
}

BOOL WINAPI hook_LineTo(HDC hdc, int x, int y) {
    if (t_hook_depth == 0) {
        HookGuard guard;
        if (GdiTranslator::instance().translate_line_to(hdc, x, y)) return TRUE;
    }
    return orig_LineTo(hdc, x, y);
}

BOOL WINAPI hook_ExtTextOutW(HDC hdc, int x, int y, UINT opts, const RECT* lprect,
                             LPCWSTR str, UINT count, const INT* dx) {
    if (t_hook_depth == 0 && !(opts & ETO_GLYPH_INDEX)) {
        HookGuard guard;
        if (GdiTranslator::instance().translate_ext_text_out(hdc, x, y, opts, lprect, str, count)) {
            return TRUE;
        }
    }
    return orig_ExtTextOutW(hdc, x, y, opts, lprect, str, count, dx);
}

int WINAPI hook_DrawTextW(HDC hdc, LPCWSTR str, int count, LPRECT rc, UINT fmt) {
    if (t_hook_depth == 0) {
        HookGuard guard;
        if (GdiTranslator::instance().translate_draw_text(hdc, str, count, rc, fmt)) {
            return rc ? (rc->bottom - rc->top) : 1;
        }
    }
    return orig_DrawTextW(hdc, str, count, rc, fmt);
}

BOOL WINAPI hook_BitBlt(HDC dst, int dx, int dy, int w, int h, HDC src, int sx, int sy, DWORD rop) {
    if (t_hook_depth == 0) {
        HookGuard guard;
        if (GdiTranslator::instance().translate_bitblt(dst, dx, dy, w, h, src, sx, sy, rop)) {
            return TRUE;
        }
    }
    return orig_BitBlt(dst, dx, dy, w, h, src, sx, sy, rop);
}

BOOL WINAPI hook_StretchBlt(HDC dst, int dx, int dy, int dw, int dh,
                            HDC src, int sx, int sy, int sw, int sh, DWORD rop) {
    if (t_hook_depth == 0) {
        HookGuard guard;
        if (GdiTranslator::instance().translate_stretchblt(dst, dx, dy, dw, dh, src, sx, sy, sw, sh, rop)) {
            return TRUE;
        }
    }
    return orig_StretchBlt(dst, dx, dy, dw, dh, src, sx, sy, sw, sh, rop);
}

HDC WINAPI hook_CreateCompatibleDC(HDC hdc) {
    HDC mem = orig_CreateCompatibleDC(hdc);
    if (mem && t_hook_depth == 0) {
        HookGuard guard;
        GdiTranslator::instance().on_create_compatible_dc(mem);
    }
    return mem;
}

BOOL WINAPI hook_DeleteDC(HDC hdc) {
    if (hdc && t_hook_depth == 0) {
        HookGuard guard;
        GdiTranslator::instance().on_delete_dc(hdc);
    }
    return orig_DeleteDC(hdc);
}

HFONT WINAPI hook_CreateFontIndirectW(const LOGFONTW* lplf) {
    if (lplf && t_hook_depth == 0 && !GdiTranslator::instance().is_live_bypass()) {
        bool want_mod = g_profile.modernize_fonts;
        bool want_scale = (g_profile.font_scale < 0.98f || g_profile.font_scale > 1.02f);
        if (want_mod || want_scale) {
            HookGuard guard;
            LOGFONTW mod = *lplf;
            bool changed = false;
            if (want_mod) changed |= GdiTranslator::modernize_logfont(mod);
            if (want_scale) changed |= LayoutEngine::scale_logfont(mod, g_profile.font_scale);
            if (changed) return orig_CreateFontIndirectW(&mod);
        }
    }
    return orig_CreateFontIndirectW(lplf);
}

HFONT WINAPI hook_CreateFontIndirectA(const LOGFONTA* lplf) {
    if (lplf && t_hook_depth == 0 && !GdiTranslator::instance().is_live_bypass()) {
        bool want_mod = g_profile.modernize_fonts;
        bool want_scale = (g_profile.font_scale < 0.98f || g_profile.font_scale > 1.02f);
        if (want_mod || want_scale) {
            HookGuard guard;
            LOGFONTW wlf = {};
            wlf.lfHeight = lplf->lfHeight;
            wlf.lfWidth = lplf->lfWidth;
            wlf.lfEscapement = lplf->lfEscapement;
            wlf.lfOrientation = lplf->lfOrientation;
            wlf.lfWeight = lplf->lfWeight;
            wlf.lfItalic = lplf->lfItalic;
            wlf.lfUnderline = lplf->lfUnderline;
            wlf.lfStrikeOut = lplf->lfStrikeOut;
            wlf.lfCharSet = lplf->lfCharSet;
            wlf.lfOutPrecision = lplf->lfOutPrecision;
            wlf.lfClipPrecision = lplf->lfClipPrecision;
            wlf.lfQuality = lplf->lfQuality;
            wlf.lfPitchAndFamily = lplf->lfPitchAndFamily;
            MultiByteToWideChar(CP_ACP, 0, lplf->lfFaceName, -1, wlf.lfFaceName, LF_FACESIZE);
            bool changed = false;
            if (want_mod) changed |= GdiTranslator::modernize_logfont(wlf);
            if (want_scale) changed |= LayoutEngine::scale_logfont(wlf, g_profile.font_scale);
            if (changed) {
                LOGFONTA mod = *lplf;
                mod.lfHeight = wlf.lfHeight;
                mod.lfWidth = wlf.lfWidth;
                mod.lfQuality = wlf.lfQuality;
                WideCharToMultiByte(CP_ACP, 0, wlf.lfFaceName, -1, mod.lfFaceName, LF_FACESIZE, nullptr, nullptr);
                return orig_CreateFontIndirectA(&mod);
            }
        }
    }
    return orig_CreateFontIndirectA(lplf);
}

using PfnIsProcessorFeaturePresent = BOOL(WINAPI*)(DWORD);
using PfnGetEnabledXStateFeatures  = DWORD64(WINAPI*)();

PfnIsProcessorFeaturePresent orig_IsProcessorFeaturePresent = nullptr;
PfnGetEnabledXStateFeatures  orig_GetEnabledXStateFeatures  = nullptr;

BOOL WINAPI hook_IsProcessorFeaturePresent(DWORD feature) {
    // Report emulated ISA tiers as available when AVX-to-SSE spoofing is active:
    // 13=SSE3, 17=XSAVE, 36=SSSE3, 37=SSE4.1, 38=SSE4.2, 39=AVX, 40=AVX2
    if (CpuIsaRedirect::instance().is_spoofing()) {
        switch (feature) {
            case 13: case 17: case 36: case 37: case 38: case 39: case 40:
                return TRUE;
            default:
                break;
        }
    }
    return orig_IsProcessorFeaturePresent ? orig_IsProcessorFeaturePresent(feature) : FALSE;
}

DWORD64 WINAPI hook_GetEnabledXStateFeatures() {
    DWORD64 base = orig_GetEnabledXStateFeatures ? orig_GetEnabledXStateFeatures() : 0x03ull;
    if (CpuIsaRedirect::instance().is_spoofing()) {
        // XSTATE_MASK_LEGACY_FLOATING_POINT (0x1) | XSTATE_MASK_LEGACY_SSE (0x2) | XSTATE_MASK_AVX (0x4)
        return base | 0x07ull;
    }
    return base;
}

template <typename Fn>
void create_api_hook(LPCWSTR mod_name, LPCSTR proc_name, Fn detour, Fn* orig) {
    MH_CreateHookApi(mod_name, proc_name, reinterpret_cast<void*>(detour), reinterpret_cast<void**>(orig));
}

} // namespace

void runtime_install_hooks(const AppProfile& profile) {
    if (g_hooks_installed) return;
    g_profile = profile;

    // Arm AVX/AVX2-to-SSE CPU ISA Redirect BEFORE app entry point / CRT __isa_available_init runs
    bool avx_active = CpuIsaRedirect::instance().install(g_profile.cpu_isa_redirect);

    DpiMapper::instance().init_process(g_profile);
    ThemeEngine::instance().set_theme_pack(g_profile.theme_pack);
    GdiTranslator::instance().configure(g_profile);

    if (MH_Initialize() != MH_OK) {
        log_msg(LogLevel::Error, "hooks", "MH_Initialize failed!");
        return;
    }

    // CPU ISA feature API hooks (when AVX-to-SSE spoofing is active)
    if (avx_active && CpuIsaRedirect::instance().is_spoofing()) {
        HMODULE hkbase = GetModuleHandleW(L"kernelbase.dll");
        if (hkbase && GetProcAddress(hkbase, "IsProcessorFeaturePresent")) {
            create_api_hook(L"kernelbase.dll", "IsProcessorFeaturePresent",
                            &hook_IsProcessorFeaturePresent, &orig_IsProcessorFeaturePresent);
        } else {
            create_api_hook(L"kernel32.dll", "IsProcessorFeaturePresent",
                            &hook_IsProcessorFeaturePresent, &orig_IsProcessorFeaturePresent);
        }
        if (hkbase && GetProcAddress(hkbase, "GetEnabledXStateFeatures")) {
            create_api_hook(L"kernelbase.dll", "GetEnabledXStateFeatures",
                            &hook_GetEnabledXStateFeatures, &orig_GetEnabledXStateFeatures);
        } else {
            HMODULE hk32 = GetModuleHandleW(L"kernel32.dll");
            if (hk32 && GetProcAddress(hk32, "GetEnabledXStateFeatures")) {
                create_api_hook(L"kernel32.dll", "GetEnabledXStateFeatures",
                                &hook_GetEnabledXStateFeatures, &orig_GetEnabledXStateFeatures);
            }
        }
    }

    // USER32 hooks
    create_api_hook(L"user32.dll", "CreateWindowExW", &hook_CreateWindowExW, &orig_CreateWindowExW);
    create_api_hook(L"user32.dll", "CreateWindowExA", &hook_CreateWindowExA, &orig_CreateWindowExA);
    create_api_hook(L"user32.dll", "DestroyWindow",   &hook_DestroyWindow,   &orig_DestroyWindow);
    create_api_hook(L"user32.dll", "BeginPaint",      &hook_BeginPaint,      &orig_BeginPaint);
    create_api_hook(L"user32.dll", "EndPaint",        &hook_EndPaint,        &orig_EndPaint);
    create_api_hook(L"user32.dll", "GetSysColor",     &hook_GetSysColor,     &orig_GetSysColor);
    create_api_hook(L"user32.dll", "GetSysColorBrush",&hook_GetSysColorBrush,&orig_GetSysColorBrush);
    create_api_hook(L"user32.dll", "FillRect",        &hook_FillRect,        &orig_FillRect);
    create_api_hook(L"user32.dll", "DrawTextW",       &hook_DrawTextW,       &orig_DrawTextW);

    // GDI32 hooks
    if (g_profile.gdi_translation) {
        create_api_hook(L"gdi32.dll", "Rectangle",  &hook_Rectangle,  &orig_Rectangle);
        create_api_hook(L"gdi32.dll", "RoundRect",  &hook_RoundRect,  &orig_RoundRect);
        create_api_hook(L"gdi32.dll", "Ellipse",    &hook_Ellipse,    &orig_Ellipse);
        create_api_hook(L"gdi32.dll", "LineTo",     &hook_LineTo,     &orig_LineTo);
        create_api_hook(L"gdi32.dll", "ExtTextOutW",&hook_ExtTextOutW,&orig_ExtTextOutW);
        create_api_hook(L"gdi32.dll", "BitBlt",     &hook_BitBlt,     &orig_BitBlt);
        create_api_hook(L"gdi32.dll", "StretchBlt", &hook_StretchBlt, &orig_StretchBlt);
        if (g_profile.memdc_vector_replay) {
            create_api_hook(L"gdi32.dll", "CreateCompatibleDC", &hook_CreateCompatibleDC, &orig_CreateCompatibleDC);
            create_api_hook(L"gdi32.dll", "DeleteDC",           &hook_DeleteDC,           &orig_DeleteDC);
        }
    }
    create_api_hook(L"gdi32.dll", "CreateFontIndirectW", &hook_CreateFontIndirectW, &orig_CreateFontIndirectW);
    create_api_hook(L"gdi32.dll", "CreateFontIndirectA", &hook_CreateFontIndirectA, &orig_CreateFontIndirectA);

    MH_EnableHook(MH_ALL_HOOKS);
    g_hooks_installed = true;

    log_msg(LogLevel::Info, "hooks",
            "Installed Win32/GDI hooks (backend=%s, theme=%s, backdrop=%s, smart_dark=%s, dpi=%s, memdc=%d, fonts=%d, ui_scale=%.2f, font_scale=%.2f, resize_dlg=%d, fps=%d, xp_chrome=%d, avx_redirect=%s[%s])",
            to_string(g_profile.backend), to_string(g_profile.theme_pack), to_string(g_profile.backdrop),
            to_string(g_profile.smart_dark), to_string(g_profile.dpi_mode),
            g_profile.memdc_vector_replay ? 1 : 0, g_profile.modernize_fonts ? 1 : 0,
            static_cast<double>(g_profile.ui_scale), static_cast<double>(g_profile.font_scale),
            g_profile.resizable_dialogs ? 1 : 0, g_profile.fps_limit,
            g_profile.force_xp_chrome ? 1 : 0,
            to_string(g_profile.cpu_isa_redirect), avx_active ? "active" : "idle");
}

namespace {

struct RetroEnumCtx {
    DWORD pid;
    int* count;
};

BOOL CALLBACK enum_child_retro_cb(HWND child, LPARAM) {
    ThemeEngine::instance().apply_to_child_control(child, g_profile);
    return TRUE;
}

BOOL CALLBACK enum_top_retro_cb(HWND hwnd, LPARAM lp) {
    auto* c = reinterpret_cast<RetroEnumCtx*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == c->pid && IsWindowVisible(hwnd)) {
        attach_window(hwnd);
        EnumChildWindows(hwnd, &enum_child_retro_cb, 0);
        RedrawWindow(hwnd, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN | RDW_ERASE);
        (*c->count)++;
    }
    return TRUE;
}

} // namespace

void runtime_retro_attach_existing_windows() {
    if (!g_hooks_installed) return;
    int count = 0;
    RetroEnumCtx ctx{GetCurrentProcessId(), &count};
    EnumWindows(&enum_top_retro_cb, reinterpret_cast<LPARAM>(&ctx));
    if (count > 0) {
        log_msg(LogLevel::Info, "hooks", "Hot-attach retro-styled %d existing top-level window(s)", count);
    }
}

void runtime_uninstall_hooks() {
    if (!g_hooks_installed) return;
    g_hooks_installed = false;
    MH_DisableHook(MH_ALL_HOOKS);
    MH_Uninitialize();
    CpuIsaRedirect::instance().uninstall();
    GdiTranslator::instance().shutdown();
    LayoutEngine::instance().shutdown();
    ThemeEngine::instance().shutdown();
}

} // namespace fr
