#include "fastredirect/ultrasearch.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace fr {

namespace {

enum class CmpOp { Eq, Ne, Gt, Ge, Lt, Le };

enum class TermKind {
    FreeText,
    Name,
    Path,
    Ext,
    Bits,
    Kind,
    Score,
    Size,
    Status,
    Manifest,
    Imports,
    Framework,
    Signed,
    Gdi,
    Isa
};

struct ParsedTerm {
    bool negated = false;
    TermKind kind = TermKind::FreeText;
    CmpOp op = CmpOp::Eq;
    std::vector<std::string> values; // OR alternatives (split by '|')
    int64_t num_val = 0;
};

bool wildcard_match(const char* pat, const char* str) {
    const char* star = nullptr;
    const char* ss = str;
    while (*str) {
        if (*pat == '?' || *pat == *str) { ++pat; ++str; }
        else if (*pat == '*') { star = pat++; ss = str; }
        else if (star) { pat = star + 1; str = ++ss; }
        else return false;
    }
    while (*pat == '*') ++pat;
    return *pat == '\0';
}

bool str_match(const std::string& hay, const std::string& needle) {
    if (needle.empty()) return true;
    if (needle.find('*') != std::string::npos || needle.find('?') != std::string::npos) {
        return wildcard_match(needle.c_str(), hay.c_str());
    }
    return hay.find(needle) != std::string::npos;
}

std::vector<std::string> split_pipes(const std::string& s) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= s.size()) {
        size_t p = s.find('|', start);
        if (p == std::string::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, p - start));
        start = p + 1;
    }
    return out;
}

int64_t parse_size_bytes(const std::string& s) {
    if (s.empty()) return 0;
    char* end = nullptr;
    double val = std::strtod(s.c_str(), &end);
    if (!end || end == s.c_str()) return 0;
    char u = static_cast<char>(std::tolower(static_cast<unsigned char>(*end)));
    if (u == 'k') val *= 1024.0;
    else if (u == 'm') val *= 1024.0 * 1024.0;
    else if (u == 'g') val *= 1024.0 * 1024.0 * 1024.0;
    return static_cast<int64_t>(val);
}

bool compare_num(int64_t actual, CmpOp op, int64_t target) {
    switch (op) {
        case CmpOp::Eq: return actual == target;
        case CmpOp::Ne: return actual != target;
        case CmpOp::Gt: return actual > target;
        case CmpOp::Ge: return actual >= target;
        case CmpOp::Lt: return actual < target;
        case CmpOp::Le: return actual <= target;
    }
    return false;
}

std::vector<std::string> tokenize(const std::string& q) {
    std::vector<std::string> toks;
    size_t i = 0;
    const size_t n = q.size();
    while (i < n) {
        while (i < n && std::isspace(static_cast<unsigned char>(q[i]))) ++i;
        if (i >= n) break;
        std::string cur;
        bool in_quotes = false;
        while (i < n) {
            char c = q[i];
            if (c == '"') {
                in_quotes = !in_quotes;
                ++i;
            } else if (!in_quotes && std::isspace(static_cast<unsigned char>(c))) {
                break;
            } else {
                cur.push_back(c);
                ++i;
            }
        }
        if (!cur.empty()) toks.push_back(std::move(cur));
    }
    return toks;
}

bool parse_cmp_prefix(const std::string& tok, const std::string& field, CmpOp& op, std::string& rhs) {
    if (tok.rfind(field, 0) != 0) return false;
    size_t pos = field.size();
    if (pos >= tok.size()) return false;
    if (tok.compare(pos, 2, ">=") == 0) { op = CmpOp::Ge; rhs = tok.substr(pos + 2); return true; }
    if (tok.compare(pos, 2, "<=") == 0) { op = CmpOp::Le; rhs = tok.substr(pos + 2); return true; }
    if (tok.compare(pos, 2, "!=") == 0) { op = CmpOp::Ne; rhs = tok.substr(pos + 2); return true; }
    if (tok[pos] == '>') { op = CmpOp::Gt; rhs = tok.substr(pos + 1); return true; }
    if (tok[pos] == '<') { op = CmpOp::Lt; rhs = tok.substr(pos + 1); return true; }
    if (tok[pos] == '=' || tok[pos] == ':') { op = CmpOp::Eq; rhs = tok.substr(pos + 1); return true; }
    return false;
}

std::vector<ParsedTerm> parse_query(const std::string& q) {
    std::vector<ParsedTerm> terms;
    for (auto raw : tokenize(q)) {
        ParsedTerm t;
        std::string tok = to_lower_a(raw);
        if (!tok.empty() && (tok[0] == '-' || tok[0] == '!')) {
            t.negated = true;
            tok.erase(0, 1);
        }
        if (tok.empty()) continue;

        // Quick shorthand flags: -signed, signed, patched, wrapped, nodpi
        if (tok == "signed") { t.kind = TermKind::Signed; t.values = {"yes"}; terms.push_back(t); continue; }
        if (tok == "unsigned") { t.kind = TermKind::Signed; t.values = {"no"}; terms.push_back(t); continue; }
        if (tok == "patched") { t.kind = TermKind::Status; t.values = {"patched"}; terms.push_back(t); continue; }
        if (tok == "wrapped") { t.kind = TermKind::Status; t.values = {"wrapped"}; terms.push_back(t); continue; }
        if (tok == "nodpi") { t.kind = TermKind::Manifest; t.values = {"nodpi"}; terms.push_back(t); continue; }

        CmpOp op = CmpOp::Eq;
        std::string rhs;
        if (parse_cmp_prefix(tok, "score", op, rhs)) {
            t.kind = TermKind::Score; t.op = op; t.num_val = std::atoll(rhs.c_str());
        } else if (parse_cmp_prefix(tok, "size", op, rhs)) {
            t.kind = TermKind::Size; t.op = op; t.num_val = parse_size_bytes(rhs);
        } else if (tok.rfind("bits:", 0) == 0) {
            t.kind = TermKind::Bits; t.values = split_pipes(tok.substr(5));
        } else if (tok.rfind("kind:", 0) == 0 || tok.rfind("type:", 0) == 0) {
            t.kind = TermKind::Kind; t.values = split_pipes(tok.substr(5));
        } else if (tok.rfind("status:", 0) == 0) {
            t.kind = TermKind::Status; t.values = split_pipes(tok.substr(7));
        } else if (tok.rfind("manifest:", 0) == 0) {
            t.kind = TermKind::Manifest; t.values = split_pipes(tok.substr(9));
        } else if (tok.rfind("imports:", 0) == 0 || tok.rfind("import:", 0) == 0) {
            size_t c = tok.find(':');
            t.kind = TermKind::Imports; t.values = split_pipes(tok.substr(c + 1));
        } else if (tok.rfind("framework:", 0) == 0 || tok.rfind("fw:", 0) == 0) {
            size_t c = tok.find(':');
            t.kind = TermKind::Framework; t.values = split_pipes(tok.substr(c + 1));
        } else if (tok.rfind("ext:", 0) == 0) {
            t.kind = TermKind::Ext; t.values = split_pipes(tok.substr(4));
        } else if (tok.rfind("path:", 0) == 0) {
            t.kind = TermKind::Path; t.values = split_pipes(tok.substr(5));
        } else if (tok.rfind("name:", 0) == 0) {
            t.kind = TermKind::Name; t.values = split_pipes(tok.substr(5));
        } else if (tok.rfind("signed:", 0) == 0) {
            t.kind = TermKind::Signed; t.values = split_pipes(tok.substr(7));
        } else if (tok.rfind("gdi:", 0) == 0) {
            t.kind = TermKind::Gdi; t.values = split_pipes(tok.substr(4));
        } else if (tok.rfind("isa:", 0) == 0 || tok.rfind("cpu:", 0) == 0) {
            t.kind = TermKind::Isa; t.values = split_pipes(tok.substr(4));
        } else {
            t.kind = TermKind::FreeText;
            t.values = split_pipes(tok);
        }
        terms.push_back(std::move(t));
    }
    return terms;
}

bool eval_term(const UltraFindEntry& e, const ParsedTerm& t) {
    const auto& info = e.info;
    bool hit = false;

    switch (t.kind) {
        case TermKind::FreeText: {
            std::string kstr = to_lower_a(to_string(info.kind));
            for (const auto& v : t.values) {
                if (str_match(e.lower_name, v) || str_match(e.lower_path, v) || str_match(kstr, v)) {
                    hit = true; break;
                }
            }
            break;
        }
        case TermKind::Name:
            for (const auto& v : t.values) if (str_match(e.lower_name, v)) { hit = true; break; }
            break;
        case TermKind::Path:
            for (const auto& v : t.values) if (str_match(e.lower_path, v)) { hit = true; break; }
            break;
        case TermKind::Ext: {
            size_t dot = e.lower_name.find_last_of('.');
            std::string ext = (dot != std::string::npos) ? e.lower_name.substr(dot + 1) : "";
            for (const auto& v : t.values) {
                std::string cv = (!v.empty() && v[0] == '.') ? v.substr(1) : v;
                if (ext == cv) { hit = true; break; }
            }
            break;
        }
        case TermKind::Bits:
            for (const auto& v : t.values) {
                if (std::atoi(v.c_str()) == info.bits) { hit = true; break; }
            }
            break;
        case TermKind::Kind: {
            std::string kstr = to_lower_a(to_string(info.kind));
            for (const auto& v : t.values) {
                if ((v == "dos" || v == "dos16") && info.kind == BinaryKind::Dos16) { hit = true; break; }
                if (v == "win16" && info.kind == BinaryKind::Win16) { hit = true; break; }
                if ((v == "console" || v == "cui") && info.kind == BinaryKind::Win32Console) { hit = true; break; }
                if ((v == "legacy" || v == "gui") && info.kind == BinaryKind::Win32LegacyGui) { hit = true; break; }
                if (v == "modern" && info.kind == BinaryKind::Win32Modern) { hit = true; break; }
                if (kstr.find(v) != std::string::npos) { hit = true; break; }
            }
            break;
        }
        case TermKind::Score:
            hit = compare_num(info.legacy_score, t.op, t.num_val);
            break;
        case TermKind::Size:
            hit = compare_num(static_cast<int64_t>(e.file_size), t.op, t.num_val);
            break;
        case TermKind::Status:
            for (const auto& v : t.values) {
                if (v == "patched" && info.is_already_patched) { hit = true; break; }
                if (v == "wrapped" && info.has_proxy_deployed) { hit = true; break; }
                if (v == "signed" && info.is_signed) { hit = true; break; }
                if (v == "unsigned" && !info.is_signed) { hit = true; break; }
                if (v == "clean" && !info.is_already_patched && !info.has_proxy_deployed) { hit = true; break; }
            }
            break;
        case TermKind::Manifest:
            for (const auto& v : t.values) {
                if (v == "dpi" && info.has_dpi_manifest) { hit = true; break; }
                if (v == "nodpi" && !info.has_dpi_manifest) { hit = true; break; }
                if (v == "comctl" && info.has_comctl_v6) { hit = true; break; }
                if (v == "nocomctl" && !info.has_comctl_v6) { hit = true; break; }
                if (v == "none" && !info.has_manifest) { hit = true; break; }
            }
            break;
        case TermKind::Imports:
            for (const auto& imp : info.imports) {
                std::string low = to_lower_a(imp);
                for (const auto& v : t.values) {
                    if (low.find(v) != std::string::npos) { hit = true; break; }
                }
                if (hit) break;
            }
            break;
        case TermKind::Framework: {
            std::string fw = to_lower_a(to_string(info.framework));
            for (const auto& v : t.values) {
                if (v == "any" && info.framework != LegacyFramework::None) { hit = true; break; }
                if (fw.find(v) != std::string::npos) { hit = true; break; }
            }
            break;
        }
        case TermKind::Signed: {
            bool want = (!t.values.empty() && (t.values[0] == "yes" || t.values[0] == "true" || t.values[0] == "1"));
            hit = (info.is_signed == want);
            break;
        }
        case TermKind::Gdi: {
            bool want = (!t.values.empty() && (t.values[0] == "yes" || t.values[0] == "true" || t.values[0] == "1"));
            hit = (info.uses_gdi == want);
            break;
        }
        case TermKind::Isa: {
            for (const auto& v : t.values) {
                if (v == "avx" && (info.cpu_isa.uses_avx || info.cpu_isa.uses_avx2)) { hit = true; break; }
                if (v == "avx2" && info.cpu_isa.uses_avx2) { hit = true; break; }
                if ((v == "fma" || v == "fma3") && info.cpu_isa.uses_fma) { hit = true; break; }
                if ((v == "bmi" || v == "bmi1" || v == "bmi2") && info.cpu_isa.uses_bmi) { hit = true; break; }
                if (v == "f16c" && info.cpu_isa.uses_f16c) { hit = true; break; }
                if (v == "sse4" && info.cpu_isa.uses_sse4) { hit = true; break; }
                if (v == "any" && info.cpu_isa.requires_newer_than_sse2()) { hit = true; break; }
            }
            break;
        }
    }

    return t.negated ? !hit : hit;
}

bool eval_all(const UltraFindEntry& e, const std::vector<ParsedTerm>& terms) {
    for (const auto& t : terms) {
        if (!eval_term(e, t)) return false;
    }
    return true;
}

} // namespace

UltraSearchResult UltraSearchEngine::query(const std::vector<UltraFindEntry>& entries,
                                           const std::string& query_utf8,
                                           size_t limit) {
    LARGE_INTEGER freq = {}, t0 = {}, t1 = {};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    UltraSearchResult res;
    res.total_scanned = entries.size();

    auto terms = parse_query(query_utf8);
    if (terms.empty()) {
        size_t cap = (limit > 0 && limit < entries.size()) ? limit : entries.size();
        res.matched_indices.reserve(cap);
        for (size_t i = 0; i < cap; ++i) res.matched_indices.push_back(i);
    } else {
        for (size_t i = 0; i < entries.size(); ++i) {
            if (eval_all(entries[i], terms)) {
                res.matched_indices.push_back(i);
                if (limit > 0 && res.matched_indices.size() >= limit) break;
            }
        }
    }

    QueryPerformanceCounter(&t1);
    res.elapsed_ms = (freq.QuadPart > 0)
                         ? (static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart))
                         : 0.0;
    return res;
}

bool UltraSearchEngine::matches_single(const PeInspectionResult& info,
                                       uint64_t file_size,
                                       const std::string& query_utf8) {
    auto terms = parse_query(query_utf8);
    if (terms.empty()) return true;
    UltraFindEntry tmp;
    tmp.info = info;
    tmp.file_size = file_size;
    tmp.lower_path = to_lower_a(wide_to_utf8(info.path));
    tmp.lower_name = to_lower_a(wide_to_utf8(get_filename_w(info.path)));
    return eval_all(tmp, terms);
}

const std::vector<UltraSearchPreset>& UltraSearchEngine::builtin_presets() {
    static const std::vector<UltraSearchPreset> kPresets = {
        {"All Indexed",             "",                                    "Show every indexed executable"},
        {"Legacy GUI (Score >= 50)","kind:legacy score>=50",               "Win9x/XP/Win7 GDI GUI apps needing GPU/DPI upgrade"},
        {"32-bit XP GDI Classics",  "bits:32 kind:legacy imports:gdi32",   "Classic 32-bit GDI Win32 applications"},
        {"16-bit DOS & Win16",      "bits:16",                             "16-bit DOS (MZ) and Win16 (NE) executables"},
        {"Unsigned & Patchable",    "score>=40 -signed -patched",          "High-value legacy targets safe for static PE patching"},
        {"VB6 / MFC / DirectDraw",  "imports:msvbvm60|mfc42|ddraw|d3d8",   "Classic runtime & DirectDraw titles"},
        {"MSHTML / WebView2",       "framework:mshtml|webview2",           "Apps eligible for UltraView2 Chromium engine swap"},
        {"Legacy Console Apps",     "kind:console",                        "Win32 Console (CUI) binaries for GPU Console Renderer"},
        {"Patched or Wrapped",      "status:patched|wrapped",              "Apps already modernized by FastRedirect"}
    };
    return kPresets;
}

} // namespace fr
