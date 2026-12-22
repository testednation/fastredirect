#include "fastredirect/gdi_translator.h"
#include "fastredirect/dpi_mapper.h"
#include "fastredirect/layout_engine.h"
#include "fastredirect/theme_engine.h"
#include "fastredirect/watchdog.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace fr {

GdiTranslator& GdiTranslator::instance() {
    static GdiTranslator inst;
    return inst;
}

void GdiTranslator::configure(const AppProfile& profile) {
    LockGuard lk(mutex_);
    profile_ = profile;
    LARGE_INTEGER freq = {};
    if (QueryPerformanceFrequency(&freq) && freq.QuadPart > 0) {
        qpc_freq_ = freq.QuadPart;
    }
}

void GdiTranslator::on_create_compatible_dc(HDC mem_dc) {
    if (!mem_dc || !profile_.memdc_vector_replay) return;
    LockGuard lk(mutex_);
    if (mem_dcs_.size() < 256) {
        mem_dcs_[mem_dc].clear();
    }
}

void GdiTranslator::on_delete_dc(HDC hdc) {
    if (!hdc) return;
    LockGuard lk(mutex_);
    mem_dcs_.erase(hdc);
}

bool GdiTranslator::record_mem_dc_cmd(HDC hdc, const GpuDrawCmd& cmd) {
    if (!hdc || !profile_.memdc_vector_replay) return false;
    LockGuard lk(mutex_);
    auto it = mem_dcs_.find(hdc);
    if (it == mem_dcs_.end()) return false;
    if (it->second.size() < 2048) {
        it->second.push_back(cmd);
    }
    return true;
}

bool GdiTranslator::toggle_tweaker() {
    LockGuard lk(mutex_);
    tweaker_visible_ = !tweaker_visible_;
    tweaker_status_.clear();
    return tweaker_visible_;
}

bool GdiTranslator::toggle_live_bypass() {
    LockGuard lk(mutex_);
    live_bypass_ = !live_bypass_;
    tweaker_status_ = live_bypass_ ? L"A/B Bypass: ORIGINAL" : L"A/B Bypass: MODERNIZED";
    return live_bypass_;
}

bool GdiTranslator::modernize_logfont(LOGFONTW& lf) {
    std::wstring face = to_lower_w(lf.lfFaceName);
    if (face == L"ms sans serif" || face == L"microsoft sans serif" ||
        face == L"ms shell dlg" || face == L"ms shell dlg 2" ||
        face == L"system" || face == L"tahoma" || face == L"helv") {
        wcsncpy(lf.lfFaceName, L"Segoe UI", LF_FACESIZE - 1);
        lf.lfFaceName[LF_FACESIZE - 1] = L'\0';
        lf.lfQuality = CLEARTYPE_QUALITY;
        return true;
    }
    if (face == L"fixedsys" || face == L"terminal" || face == L"courier") {
        wcsncpy(lf.lfFaceName, L"Consolas", LF_FACESIZE - 1);
        lf.lfFaceName[LF_FACESIZE - 1] = L'\0';
        lf.lfQuality = CLEARTYPE_QUALITY;
        return true;
    }
    return false;
}

bool GdiTranslator::handle_tweaker_key(WPARAM vk, HWND hwnd, AppProfile& shared_profile) {
    bool changed = false;
    bool retheme = false;
    {
        LockGuard lk(mutex_);
        if (!tweaker_visible_) return false;

        if (vk == VK_ESCAPE) {
            tweaker_visible_ = false;
            tweaker_status_.clear();
            changed = true;
        } else if (vk == '1') {
            int next = (static_cast<int>(profile_.theme_pack) + 1) % 6;
            profile_.theme_pack = static_cast<ThemePack>(next);
            shared_profile.theme_pack = profile_.theme_pack;
            tweaker_status_ = L"Theme switched";
            changed = true;
            retheme = true;
        } else if (vk == '2') {
            int next = (static_cast<int>(profile_.smart_dark) + 1) % 4;
            profile_.smart_dark = static_cast<SmartDarkMode>(next);
            shared_profile.smart_dark = profile_.smart_dark;
            tweaker_status_ = L"Smart-Dark updated";
            changed = true;
            retheme = true;
        } else if (vk == '3') {
            profile_.show_hud = !profile_.show_hud;
            shared_profile.show_hud = profile_.show_hud;
            tweaker_status_ = profile_.show_hud ? L"GPU HUD ON" : L"GPU HUD OFF";
            changed = true;
        } else if (vk == '4') {
            profile_.vsync = !profile_.vsync;
            shared_profile.vsync = profile_.vsync;
            tweaker_status_ = profile_.vsync ? L"VSync ON" : L"VSync OFF";
            changed = true;
        } else if (vk == '5') {
            profile_.force_xp_chrome = !profile_.force_xp_chrome;
            shared_profile.force_xp_chrome = profile_.force_xp_chrome;
            tweaker_status_ = profile_.force_xp_chrome ? L"XP Chrome ON" : L"XP Chrome OFF";
            changed = true;
            retheme = true;
        } else if (vk == '6') {
            profile_.memdc_vector_replay = !profile_.memdc_vector_replay;
            shared_profile.memdc_vector_replay = profile_.memdc_vector_replay;
            tweaker_status_ = profile_.memdc_vector_replay ? L"MemDC Vector Replay ON" : L"MemDC Replay OFF";
            changed = true;
        } else if (vk == '7') {
            profile_.modernize_fonts = !profile_.modernize_fonts;
            shared_profile.modernize_fonts = profile_.modernize_fonts;
            tweaker_status_ = profile_.modernize_fonts ? L"Modern Fonts (Segoe UI) ON" : L"Modern Fonts OFF";
            changed = true;
        } else if (vk == '8') {
            live_bypass_ = !live_bypass_;
            tweaker_status_ = live_bypass_ ? L"A/B Bypass: ORIGINAL" : L"A/B Bypass: MODERNIZED";
            changed = true;
            retheme = true;
        } else if (vk == '9') {
            static const float kScales[] = {1.0f, 1.25f, 1.5f, 1.75f, 2.0f};
            int next_i = 0;
            for (int k = 0; k < 5; ++k) {
                if (profile_.ui_scale < kScales[k] - 0.05f) { next_i = k; break; }
            }
            profile_.ui_scale = kScales[next_i];
            shared_profile.ui_scale = profile_.ui_scale;
            wchar_t sb[64];
            swprintf(sb, 64, L"UI Scale -> %.2fx", static_cast<double>(profile_.ui_scale));
            tweaker_status_ = sb;
            changed = true;
        } else if (vk == '0') {
            static const float kFScales[] = {1.0f, 1.15f, 1.30f, 1.50f};
            int next_i = 0;
            for (int k = 0; k < 4; ++k) {
                if (profile_.font_scale < kFScales[k] - 0.04f) { next_i = k; break; }
            }
            profile_.font_scale = kFScales[next_i];
            shared_profile.font_scale = profile_.font_scale;
            wchar_t fb[64];
            swprintf(fb, 64, L"Font Scale -> %.2fx", static_cast<double>(profile_.font_scale));
            tweaker_status_ = fb;
            changed = true;
        } else if (vk == 'R') {
            profile_.resizable_dialogs = !profile_.resizable_dialogs;
            shared_profile.resizable_dialogs = profile_.resizable_dialogs;
            if (hwnd && profile_.resizable_dialogs) {
                LayoutEngine::instance().attach_window(hwnd, shared_profile);
            }
            tweaker_status_ = profile_.resizable_dialogs ? L"Resizable Dialogs ON" : L"Resizable Dialogs OFF";
            changed = true;
        } else if (vk == 'P') {
            // Make Permanent directly from inside the live app!
            std::wstring exe = get_exe_path_w();
            std::string key = to_lower_a(wide_to_utf8(get_filename_w(exe)));
            auto cfg = GlobalConfig::load_for_current_process(get_module_dir_w());
            cfg.apps[key] = profile_;
            cfg.watch_enabled = true;
            if (std::find(cfg.watch_always.begin(), cfg.watch_always.end(), key) == cfg.watch_always.end()) {
                cfg.watch_always.push_back(key);
            }
            bool saved = cfg.save_to_file(GlobalConfig::default_user_config_path());
            // Also try dropping local fastredirect.json beside the EXE if writable
            cfg.save_to_file(get_directory_w(exe) + L"\\fastredirect.json");
            tweaker_status_ = saved ? L"PERMANENT! Profile + Auto-Hook saved" : L"Failed to save permanent rule";
            changed = true;
        } else if (vk == VK_OEM_4) { // '['
            profile_.smart_dark_strength = std::max(0.0f, profile_.smart_dark_strength - 0.1f);
            shared_profile.smart_dark_strength = profile_.smart_dark_strength;
            tweaker_status_ = L"Smart-Dark strength -10%";
            changed = true;
        } else if (vk == VK_OEM_6) { // ']'
            profile_.smart_dark_strength = std::min(1.0f, profile_.smart_dark_strength + 0.1f);
            shared_profile.smart_dark_strength = profile_.smart_dark_strength;
            tweaker_status_ = L"Smart-Dark strength +10%";
            changed = true;
        } else if (vk == 'S') {
            std::wstring exe = get_exe_path_w();
            std::string key = to_lower_a(wide_to_utf8(get_filename_w(exe)));
            auto cfg = GlobalConfig::load_for_current_process(get_module_dir_w());
            cfg.apps[key] = profile_;
            if (cfg.save_to_file(GlobalConfig::default_user_config_path())) {
                tweaker_status_ = L"Saved to fastredirect.json";
            } else {
                tweaker_status_ = L"Failed to save profile";
            }
            changed = true;
        } else {
            return false;
        }
    }

    if (retheme) {
        ThemeEngine::instance().set_theme_pack(shared_profile.theme_pack);
        if (hwnd) ThemeEngine::instance().apply_to_window(hwnd, shared_profile);
    }
    if (changed && hwnd) {
        RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN | RDW_ERASE);
    }
    return changed;
}

void GdiTranslator::draw_tweaker_overlay(WindowGpuContext& ctx) {
    if (!tweaker_visible_ || !ctx.backend || ctx.phys_w < 300 || ctx.phys_h < 220) return;

    RECT card = {12, 12, 384, 336};
    ctx.backend->draw_rect(card, RGB(18, 20, 28), true, RGB(96, 205, 255), 1.5f, 8.0f, 8.0f);

    LOGFONTW lf_title = {};
    lf_title.lfHeight = -14;
    lf_title.lfWeight = FW_BOLD;
    wcscpy(lf_title.lfFaceName, L"Segoe UI");
    RECT r_title = {24, 20, 372, 42};
    ctx.backend->draw_text(L"FastRedirect Live Tweaker (Ctrl+Shift+F12)", 42, r_title,
                           RGB(96, 205, 255), lf_title, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    LOGFONTW lf = {};
    lf.lfHeight = -12;
    lf.lfWeight = FW_NORMAL;
    wcscpy(lf.lfFaceName, L"Consolas");

    wchar_t lines[13][128];
    swprintf(lines[0], 128, L"Backend: %hs (%.2fx, Ops:%llu)", ctx.backend->name(),
             static_cast<double>(ctx.dpi_scale), static_cast<unsigned long long>(ctx.gpu_ops));
    swprintf(lines[1], 128, L"[1] Theme Pack : %hs", to_string(profile_.theme_pack));
    swprintf(lines[2], 128, L"[2] Smart-Dark : %hs (%.0f%%)", to_string(profile_.smart_dark),
             static_cast<double>(profile_.smart_dark_strength * 100.0f));
    swprintf(lines[3], 128, L"[3] GPU HUD    : %ls", profile_.show_hud ? L"ON" : L"OFF");
    swprintf(lines[4], 128, L"[4] VSync      : %ls  (FPS Cap: %d)",
             profile_.vsync ? L"ON" : L"OFF", profile_.fps_limit);
    swprintf(lines[5], 128, L"[5] XP Chrome  : %ls", profile_.force_xp_chrome ? L"ON" : L"OFF");
    swprintf(lines[6], 128, L"[6] MemDC Vec  : %ls (Replays: %llu)",
             profile_.memdc_vector_replay ? L"ON" : L"OFF",
             static_cast<unsigned long long>(ctx.memdc_replays));
    swprintf(lines[7], 128, L"[7] Mod Fonts  : %ls | [0] Font: %.2fx",
             profile_.modernize_fonts ? L"ON" : L"OFF", static_cast<double>(profile_.font_scale));
    swprintf(lines[8], 128, L"[8] A/B Bypass : %ls (Ctrl+Shift+F11)",
             live_bypass_ ? L"ORIGINAL" : L"MODERNIZED");
    swprintf(lines[9], 128, L"[9] UI Scale   : %.2fx | [R] Resize Dlg: %ls",
             static_cast<double>(profile_.ui_scale), profile_.resizable_dialogs ? L"ON" : L"OFF");
    swprintf(lines[10], 128, L"[P] Make Permanent (Save + Always Auto-Hook)");
    swprintf(lines[11], 128, L"[ / ] Strength | [S] Save | [Esc] Close");
    swprintf(lines[12], 128, L"%ls", tweaker_status_.empty() ? L"Ready" : tweaker_status_.c_str());

    for (int i = 0; i < 13; ++i) {
        RECT r = {24, 48 + i * 21, 372, 68 + i * 21};
        COLORREF col = (i == 12) ? RGB(108, 203, 95)
                     : (i == 10) ? RGB(96, 205, 255)
                     : (i == 11 ? RGB(160, 175, 195) : RGB(236, 240, 248));
        ctx.backend->draw_text(lines[i], wcslen(lines[i]), r, col, lf, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
}

bool GdiTranslator::should_gpu_redirect(HWND hwnd) const {
    if (!profile_.gdi_translation || profile_.backend == BackendPreference::GdiOnly) return false;
    if (!hwnd || !IsWindow(hwnd)) return false;

    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    if (style & WS_CHILD) return false;

    wchar_t cls[64] = {};
    if (GetClassNameW(hwnd, cls, 64) > 0) {
        // Skip system menus, tooltips, IME, and shadows
        if (wcscmp(cls, L"#32768") == 0 || wcscmp(cls, L"tooltips_class32") == 0 ||
            wcscmp(cls, L"SysShadow") == 0 || wcscmp(cls, L"IME") == 0 ||
            wcscmp(cls, L"MSCTFIME UI") == 0) {
            return false;
        }
    }
    return true;
}

void GdiTranslator::on_window_created(HWND hwnd) {
    if (!should_gpu_redirect(hwnd)) return;
    LockGuard lk(mutex_);
    if (windows_.find(hwnd) != windows_.end()) return;

    auto ctx = std::make_unique<WindowGpuContext>();
    ctx->hwnd = hwnd;
    windows_[hwnd] = std::move(ctx);
}

void GdiTranslator::on_window_resized(HWND hwnd, uint32_t phys_w, uint32_t phys_h, float dpi_scale) {
    LockGuard lk(mutex_);
    auto it = windows_.find(hwnd);
    if (it == windows_.end() || !it->second) return;
    auto& ctx = *it->second;
    ctx.phys_w = phys_w;
    ctx.phys_h = phys_h;
    ctx.dpi_scale = dpi_scale;
    if (ctx.backend && phys_w > 0 && phys_h > 0) {
        ctx.backend->resize(phys_w, phys_h, dpi_scale);
    }
}

void GdiTranslator::on_window_destroyed(HWND hwnd) {
    LockGuard lk(mutex_);
    auto it = windows_.find(hwnd);
    if (it != windows_.end()) {
        if (it->second && it->second->paint_dc) {
            active_paint_dcs_.erase(it->second->paint_dc);
        }
        windows_.erase(it);
    }
}

bool GdiTranslator::on_begin_paint(HWND hwnd, HDC hdc, const PAINTSTRUCT&) {
    if (!hdc || !should_gpu_redirect(hwnd)) return false;

    LockGuard lk(mutex_);
    auto& slot = windows_[hwnd];
    if (!slot) {
        slot = std::make_unique<WindowGpuContext>();
        slot->hwnd = hwnd;
    }

    RECT rc = {};
    if (!GetClientRect(hwnd, &rc)) return false;
    uint32_t pw = static_cast<uint32_t>(std::max<LONG>(1, rc.right - rc.left));
    uint32_t ph = static_cast<uint32_t>(std::max<LONG>(1, rc.bottom - rc.top));

    auto dpi_state = DpiMapper::instance().get_window_dpi(hwnd, profile_);
    float scale = (dpi_state.virtual_dpi_active ? dpi_state.scale : 1.0f) *
                  std::clamp(profile_.ui_scale, 0.5f, 3.0f);

    if (!slot->backend) {
        if (slot->backend_failed) return false;
        slot->backend = create_render_backend(profile_);
        if (slot->backend) {
            if (!slot->backend->initialize(hwnd, pw, ph, scale, profile_)) {
                log_msg(LogLevel::Warn, "gdi", "Backend %s failed to initialize for HWND 0x%p; falling back to GDI",
                        slot->backend->name(), hwnd);
                slot->backend.reset();
                slot->backend_failed = true;
                return false;
            }
            slot->phys_w = pw;
            slot->phys_h = ph;
            slot->dpi_scale = scale;
            log_msg(LogLevel::Info, "gdi", "Attached %s to HWND 0x%p (%ux%u, scale=%.2f)",
                    slot->backend->name(), hwnd, pw, ph, static_cast<double>(scale));
        } else {
            return false;
        }
    } else if (slot->phys_w != pw || slot->phys_h != ph || std::fabs(slot->dpi_scale - scale) > 0.01f) {
        slot->phys_w = pw;
        slot->phys_h = ph;
        slot->dpi_scale = scale;
        slot->backend->resize(pw, ph, scale);
    }

    if (!slot->backend->begin_frame()) return false;

    slot->in_paint = true;
    slot->paint_dc = hdc;
    active_paint_dcs_[hdc] = hwnd;
    return true;
}

void GdiTranslator::on_end_paint(HWND hwnd, const PAINTSTRUCT&) {
    bool should_mark_healthy = false;
    {
        LockGuard lk(mutex_);
        auto it = windows_.find(hwnd);
        if (it == windows_.end() || !it->second || !it->second->in_paint) return;

        auto& ctx = *it->second;
        if (ctx.paint_dc) {
            active_paint_dcs_.erase(ctx.paint_dc);
            ctx.paint_dc = nullptr;
        }
        ctx.in_paint = false;

        if (ctx.backend) {
            if (!live_bypass_ && profile_.smart_dark == SmartDarkMode::SysColorAndShader) {
                ctx.backend->apply_smart_dark_pass(profile_);
            }
            if (live_bypass_ && ctx.phys_w > 220 && ctx.phys_h > 40) {
                int lw = static_cast<int>(ctx.phys_w / (ctx.dpi_scale > 0.1f ? ctx.dpi_scale : 1.0f));
                RECT pill = {lw - 230, 6, lw - 6, 28};
                ctx.backend->draw_rect(pill, RGB(44, 24, 16), true, RGB(245, 158, 11), 1.0f, 5.0f, 5.0f);
                LOGFONTW lf = {};
                lf.lfHeight = -11;
                lf.lfWeight = FW_SEMIBOLD;
                wcscpy(lf.lfFaceName, L"Segoe UI");
                const wchar_t* tag = L"A/B ORIGINAL (Ctrl+Shift+F11)";
                ctx.backend->draw_text(tag, wcslen(tag), pill, RGB(255, 232, 180),
                                       lf, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            } else if (profile_.show_hud && ctx.phys_w > 220 && ctx.phys_h > 40) {
                int lw = static_cast<int>(ctx.phys_w / (ctx.dpi_scale > 0.1f ? ctx.dpi_scale : 1.0f));
                RECT pill = {lw - 250, 6, lw - 6, 28};
                ctx.backend->draw_rect(pill, RGB(18, 22, 30), true, RGB(56, 189, 248), 1.0f, 5.0f, 5.0f);
                wchar_t hud[128];
                swprintf(hud, 128, L"FR | %hs | %.2fx | F#%llu",
                         ctx.backend->name(), static_cast<double>(ctx.dpi_scale),
                         static_cast<unsigned long long>(ctx.frame_count + 1));
                LOGFONTW lf = {};
                lf.lfHeight = -11;
                lf.lfWeight = FW_SEMIBOLD;
                wcscpy(lf.lfFaceName, L"Segoe UI");
                ctx.backend->draw_text(hud, wcslen(hud), pill, RGB(230, 242, 255),
                                       lf, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
            if (tweaker_visible_) {
                draw_tweaker_overlay(ctx);
            }

            // Optional Frame Pacing / FPS Limiter
            if (profile_.fps_limit > 0 && qpc_freq_ > 0) {
                LARGE_INTEGER now = {};
                QueryPerformanceCounter(&now);
                if (ctx.last_frame_qpc > 0) {
                    double target_ms = 1000.0 / static_cast<double>(profile_.fps_limit);
                    double elapsed_ms = static_cast<double>(now.QuadPart - ctx.last_frame_qpc) * 1000.0 /
                                        static_cast<double>(qpc_freq_);
                    if (elapsed_ms < target_ms) {
                        DWORD sleep_ms = static_cast<DWORD>(target_ms - elapsed_ms);
                        if (sleep_ms > 0 && sleep_ms < 250) {
                            Sleep(sleep_ms);
                        }
                    }
                }
                QueryPerformanceCounter(&now);
                ctx.last_frame_qpc = now.QuadPart;
            }

            ctx.backend->end_frame(profile_.vsync);
            ctx.frame_count++;
            if (ctx.frame_count == 1) {
                log_msg(LogLevel::Info, "gdi",
                        "First GPU frame presented on HWND 0x%p via %s (ops=%llu, memdc_replays=%llu)",
                        hwnd, ctx.backend->name(),
                        static_cast<unsigned long long>(ctx.gpu_ops),
                        static_cast<unsigned long long>(ctx.memdc_replays));
            }
            if (!watchdog_marked_healthy_ && ctx.frame_count >= 3) {
                watchdog_marked_healthy_ = true;
                should_mark_healthy = true;
            }
        }
    }
    if (should_mark_healthy) {
        CrashWatchdog::mark_healthy(get_exe_path_w());
    }
}

WindowGpuContext* GdiTranslator::find_active_context(HDC hdc) {
    if (!hdc) return nullptr;
    LockGuard lk(mutex_);
    auto dit = active_paint_dcs_.find(hdc);
    if (dit == active_paint_dcs_.end()) return nullptr;
    auto wit = windows_.find(dit->second);
    if (wit == windows_.end() || !wit->second || !wit->second->in_paint || !wit->second->backend) {
        return nullptr;
    }
    return wit->second.get();
}

bool GdiTranslator::extract_brush_color(HDC hdc, HBRUSH br, COLORREF& out_color, bool& is_null) const {
    is_null = false;
    if (!br) br = static_cast<HBRUSH>(GetCurrentObject(hdc, OBJ_BRUSH));
    if (!br) { is_null = true; return false; }

    // Handle system color pseudo-brush handles (COLOR_* + 1)
    uintptr_t raw = reinterpret_cast<uintptr_t>(br);
    if (raw > 0 && raw <= 31) {
        out_color = GetSysColor(static_cast<int>(raw - 1));
        return true;
    }

    LOGBRUSH lb = {};
    if (GetObjectW(br, sizeof(lb), &lb) == sizeof(lb)) {
        if (lb.lbStyle == BS_NULL) { is_null = true; return true; }
        if (lb.lbStyle == BS_SOLID) {
            out_color = lb.lbColor;
            return true;
        }
    }
    return false;
}

bool GdiTranslator::extract_pen_info(HDC hdc, COLORREF& out_color, float& out_width) const {
    HPEN pen = static_cast<HPEN>(GetCurrentObject(hdc, OBJ_PEN));
    if (!pen) { out_color = 0; out_width = 0.0f; return false; }
    LOGPEN lp = {};
    if (GetObjectW(pen, sizeof(lp), &lp) == sizeof(lp)) {
        if (lp.lopnStyle == PS_NULL) { out_width = 0.0f; return true; }
        out_color = lp.lopnColor;
        out_width = lp.lopnWidth.x > 0 ? static_cast<float>(lp.lopnWidth.x) : 1.0f;
        return true;
    }
    out_color = RGB(200, 200, 200);
    out_width = 1.0f;
    return true;
}

LOGFONTW GdiTranslator::extract_font_info(HDC hdc) const {
    LOGFONTW lf = {};
    HFONT f = static_cast<HFONT>(GetCurrentObject(hdc, OBJ_FONT));
    if (!f || GetObjectW(f, sizeof(lf), &lf) != sizeof(lf)) {
        lf.lfHeight = -14;
        lf.lfWeight = FW_NORMAL;
        wcscpy(lf.lfFaceName, L"Segoe UI");
    } else if (!live_bypass_) {
        if (profile_.modernize_fonts) modernize_logfont(lf);
        if (profile_.font_scale < 0.98f || profile_.font_scale > 1.02f) {
            LayoutEngine::scale_logfont(lf, profile_.font_scale);
        }
    }
    return lf;
}

bool GdiTranslator::translate_fill_rect(HDC hdc, const RECT* rc, HBRUSH brush) {
    if (!rc) return false;
    COLORREF col = 0;
    bool is_null = false;

    auto* ctx = find_active_context(hdc);
    if (!ctx) {
        if (profile_.memdc_vector_replay && extract_brush_color(hdc, brush, col, is_null) && !is_null) {
            GpuDrawCmd cmd;
            cmd.type = GpuDrawCmd::Type::FillRect;
            cmd.rc = *rc;
            cmd.fill = col;
            cmd.has_fill = true;
            record_mem_dc_cmd(hdc, cmd);
        }
        return false;
    }

    if (!extract_brush_color(hdc, brush, col, is_null)) return false;
    if (!is_null) {
        ctx->backend->fill_rect(*rc, col, 1.0f);
        ctx->gpu_ops++;
    }
    return true;
}

bool GdiTranslator::translate_rectangle(HDC hdc, int l, int t, int r, int b) {
    COLORREF fill = 0, stroke = 0;
    bool is_null = false;
    float sw = 1.0f;
    extract_brush_color(hdc, nullptr, fill, is_null);
    extract_pen_info(hdc, stroke, sw);

    auto* ctx = find_active_context(hdc);
    if (!ctx) {
        if (profile_.memdc_vector_replay) {
            GpuDrawCmd cmd;
            cmd.type = GpuDrawCmd::Type::Rect;
            cmd.rc = {l, t, r, b};
            cmd.fill = fill;
            cmd.has_fill = !is_null;
            cmd.stroke = stroke;
            cmd.stroke_w = sw;
            record_mem_dc_cmd(hdc, cmd);
        }
        return false;
    }

    RECT rc = {l, t, r, b};
    ctx->backend->draw_rect(rc, fill, !is_null, stroke, sw, 0.0f, 0.0f);
    ctx->gpu_ops++;
    return true;
}

bool GdiTranslator::translate_round_rect(HDC hdc, int l, int t, int r, int b, int w, int h) {
    COLORREF fill = 0, stroke = 0;
    bool is_null = false;
    float sw = 1.0f;
    extract_brush_color(hdc, nullptr, fill, is_null);
    extract_pen_info(hdc, stroke, sw);

    auto* ctx = find_active_context(hdc);
    if (!ctx) {
        if (profile_.memdc_vector_replay) {
            GpuDrawCmd cmd;
            cmd.type = GpuDrawCmd::Type::Rect;
            cmd.rc = {l, t, r, b};
            cmd.fill = fill;
            cmd.has_fill = !is_null;
            cmd.stroke = stroke;
            cmd.stroke_w = sw;
            cmd.rx = w * 0.5f;
            cmd.ry = h * 0.5f;
            record_mem_dc_cmd(hdc, cmd);
        }
        return false;
    }

    RECT rc = {l, t, r, b};
    ctx->backend->draw_rect(rc, fill, !is_null, stroke, sw, w * 0.5f, h * 0.5f);
    ctx->gpu_ops++;
    return true;
}

bool GdiTranslator::translate_ellipse(HDC hdc, int l, int t, int r, int b) {
    COLORREF fill = 0, stroke = 0;
    bool is_null = false;
    float sw = 1.0f;
    extract_brush_color(hdc, nullptr, fill, is_null);
    extract_pen_info(hdc, stroke, sw);

    auto* ctx = find_active_context(hdc);
    if (!ctx) {
        if (profile_.memdc_vector_replay) {
            GpuDrawCmd cmd;
            cmd.type = GpuDrawCmd::Type::Ellipse;
            cmd.rc = {l, t, r, b};
            cmd.fill = fill;
            cmd.has_fill = !is_null;
            cmd.stroke = stroke;
            cmd.stroke_w = sw;
            record_mem_dc_cmd(hdc, cmd);
        }
        return false;
    }

    RECT rc = {l, t, r, b};
    ctx->backend->draw_ellipse(rc, fill, !is_null, stroke, sw);
    ctx->gpu_ops++;
    return true;
}

bool GdiTranslator::translate_line_to(HDC hdc, int x, int y) {
    POINT cur = {};
    GetCurrentPositionEx(hdc, &cur);
    COLORREF stroke = 0;
    float sw = 1.0f;
    extract_pen_info(hdc, stroke, sw);

    auto* ctx = find_active_context(hdc);
    if (!ctx) {
        if (profile_.memdc_vector_replay && sw > 0.0f) {
            GpuDrawCmd cmd;
            cmd.type = GpuDrawCmd::Type::Line;
            cmd.p0 = cur;
            cmd.p1 = {x, y};
            cmd.stroke = stroke;
            cmd.stroke_w = sw;
            record_mem_dc_cmd(hdc, cmd);
        }
        return false;
    }

    if (sw > 0.0f) {
        ctx->backend->draw_line(cur.x, cur.y, x, y, stroke, sw);
        ctx->gpu_ops++;
    }
    MoveToEx(hdc, x, y, nullptr);
    return true;
}

bool GdiTranslator::translate_ext_text_out(HDC hdc, int x, int y, UINT opts, const RECT* lprect,
                                           const wchar_t* text, UINT count) {
    if (!profile_.directwrite_text) return false;
    auto* ctx = find_active_context(hdc);
    if (!ctx) {
        if (profile_.memdc_vector_replay) {
            if ((opts & ETO_OPAQUE) && lprect) {
                GpuDrawCmd bg;
                bg.type = GpuDrawCmd::Type::FillRect;
                bg.rc = *lprect;
                bg.fill = GetBkColor(hdc);
                bg.has_fill = true;
                record_mem_dc_cmd(hdc, bg);
            }
            if (text && count > 0) {
                GpuDrawCmd cmd;
                cmd.type = GpuDrawCmd::Type::Text;
                cmd.rc = (lprect && (opts & ETO_CLIPPED)) ? *lprect : RECT{x, y, x + 4096, y + 256};
                cmd.text.assign(text, count);
                cmd.stroke = GetTextColor(hdc);
                cmd.font = extract_font_info(hdc);
                cmd.text_fmt = DT_LEFT | DT_TOP | DT_SINGLELINE;
                record_mem_dc_cmd(hdc, cmd);
            }
        }
        return false;
    }

    if ((opts & ETO_OPAQUE) && lprect) {
        ctx->backend->fill_rect(*lprect, GetBkColor(hdc), 1.0f);
    }
    if (text && count > 0) {
        RECT rc = {};
        if (lprect && (opts & ETO_CLIPPED)) {
            rc = *lprect;
        } else {
            rc = {x, y, x + 4096, y + 256};
        }
        LOGFONTW lf = extract_font_info(hdc);
        ctx->backend->draw_text(text, count, rc, GetTextColor(hdc), lf, DT_LEFT | DT_TOP | DT_SINGLELINE);
        ctx->gpu_ops++;
    }
    return true;
}

bool GdiTranslator::translate_draw_text(HDC hdc, const wchar_t* text, int count, RECT* rc, UINT format) {
    if (!profile_.directwrite_text || !rc || !text) return false;
    if (format & DT_CALCRECT) return false; // Let GDI calculate layout rects accurately
    size_t len = (count < 0) ? wcslen(text) : static_cast<size_t>(count);
    if (len == 0) return false;

    auto* ctx = find_active_context(hdc);
    if (!ctx) {
        if (profile_.memdc_vector_replay) {
            GpuDrawCmd cmd;
            cmd.type = GpuDrawCmd::Type::Text;
            cmd.rc = *rc;
            cmd.text.assign(text, len);
            cmd.stroke = GetTextColor(hdc);
            cmd.font = extract_font_info(hdc);
            cmd.text_fmt = format;
            record_mem_dc_cmd(hdc, cmd);
        }
        return false;
    }

    LOGFONTW lf = extract_font_info(hdc);
    ctx->backend->draw_text(text, len, *rc, GetTextColor(hdc), lf, format);
    ctx->gpu_ops++;
    return true;
}

bool GdiTranslator::translate_stretchblt(HDC dst_dc, int dx, int dy, int dw, int dh,
                                         HDC src_dc, int sx, int sy, int sw, int sh, DWORD rop) {
    if (rop != SRCCOPY || !src_dc || dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return false;
    auto* ctx = find_active_context(dst_dc);
    if (!ctx) return false;

    // 1:1 Memory-DC Vector & DirectWrite Replay for flicker-free double-buffered legacy apps
    if (profile_.memdc_vector_replay && dw == sw && dh == sh) {
        std::vector<GpuDrawCmd> replayed;
        {
            LockGuard lk(mutex_);
            auto it = mem_dcs_.find(src_dc);
            if (it != mem_dcs_.end() && !it->second.empty()) {
                replayed.swap(it->second);
            }
        }
        if (!replayed.empty()) {
            int ox = dx - sx;
            int oy = dy - sy;
            for (const auto& cmd : replayed) {
                RECT tr = {cmd.rc.left + ox, cmd.rc.top + oy, cmd.rc.right + ox, cmd.rc.bottom + oy};
                switch (cmd.type) {
                case GpuDrawCmd::Type::FillRect:
                    ctx->backend->fill_rect(tr, cmd.fill, 1.0f);
                    break;
                case GpuDrawCmd::Type::Rect:
                    ctx->backend->draw_rect(tr, cmd.fill, cmd.has_fill, cmd.stroke, cmd.stroke_w, cmd.rx, cmd.ry);
                    break;
                case GpuDrawCmd::Type::Ellipse:
                    ctx->backend->draw_ellipse(tr, cmd.fill, cmd.has_fill, cmd.stroke, cmd.stroke_w);
                    break;
                case GpuDrawCmd::Type::Line:
                    ctx->backend->draw_line(cmd.p0.x + ox, cmd.p0.y + oy,
                                            cmd.p1.x + ox, cmd.p1.y + oy, cmd.stroke, cmd.stroke_w);
                    break;
                case GpuDrawCmd::Type::Text:
                    ctx->backend->draw_text(cmd.text.c_str(), cmd.text.size(), tr,
                                            cmd.stroke, cmd.font, cmd.text_fmt);
                    break;
                }
                ctx->gpu_ops++;
            }
            ctx->memdc_replays++;
            return true;
        }
    }

    // Extract source DC region into a top-down 32-bit BGRA DIB section
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = sw;
    bmi.bmiHeader.biHeight = -sh; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC tmp_dc = CreateCompatibleDC(src_dc);
    if (!tmp_dc) return false;
    HBITMAP dib = CreateDIBSection(tmp_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        DeleteDC(tmp_dc);
        return false;
    }

    HGDIOBJ old_b = SelectObject(tmp_dc, dib);
    // Note: caller must have already entered HookGuard so this BitBlt calls the original GDI!
    BOOL ok = BitBlt(tmp_dc, 0, 0, sw, sh, src_dc, sx, sy, SRCCOPY);
    SelectObject(tmp_dc, old_b);

    if (ok) {
        RECT dst_rc = {dx, dy, dx + dw, dy + dh};
        ctx->backend->blit_bgra(bits, sw, sh, sw * 4, dst_rc, 1.0f);
        ctx->gpu_ops++;
    }

    DeleteObject(dib);
    DeleteDC(tmp_dc);
    return ok != FALSE;
}

bool GdiTranslator::translate_bitblt(HDC dst_dc, int dx, int dy, int w, int h,
                                     HDC src_dc, int sx, int sy, DWORD rop) {
    return translate_stretchblt(dst_dc, dx, dy, w, h, src_dc, sx, sy, w, h, rop);
}

void GdiTranslator::shutdown() {
    LockGuard lk(mutex_);
    active_paint_dcs_.clear();
    mem_dcs_.clear();
    windows_.clear();
}

} // namespace fr
