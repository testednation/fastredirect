#pragma once

#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace fr {

// Lightweight, zero-dependency, XP-safe C++17 JSON Value, Parser & Serializer
class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    using Array = std::vector<Json>;
    using Object = std::map<std::string, Json>;

    Json() : type_(Type::Null), bool_val_(false), num_val_(0.0) {}
    Json(std::nullptr_t) : type_(Type::Null), bool_val_(false), num_val_(0.0) {}
    Json(bool b) : type_(Type::Bool), bool_val_(b), num_val_(0.0) {}
    Json(int v) : type_(Type::Number), bool_val_(false), num_val_(static_cast<double>(v)) {}
    Json(int64_t v) : type_(Type::Number), bool_val_(false), num_val_(static_cast<double>(v)) {}
    Json(double v) : type_(Type::Number), bool_val_(false), num_val_(v) {}
    Json(const char* s) : type_(Type::String), bool_val_(false), num_val_(0.0), str_val_(s ? s : "") {}
    Json(std::string s) : type_(Type::String), bool_val_(false), num_val_(0.0), str_val_(std::move(s)) {}
    Json(Array a) : type_(Type::Array), bool_val_(false), num_val_(0.0), arr_val_(std::move(a)) {}
    Json(Object o) : type_(Type::Object), bool_val_(false), num_val_(0.0), obj_val_(std::move(o)) {}

    static Json object() { return Json(Object{}); }
    static Json array() { return Json(Array{}); }

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::Null; }
    bool is_bool() const { return type_ == Type::Bool; }
    bool is_number() const { return type_ == Type::Number; }
    bool is_string() const { return type_ == Type::String; }
    bool is_array() const { return type_ == Type::Array; }
    bool is_object() const { return type_ == Type::Object; }

    bool as_bool(bool def = false) const { return is_bool() ? bool_val_ : def; }
    double as_double(double def = 0.0) const { return is_number() ? num_val_ : def; }
    int as_int(int def = 0) const { return is_number() ? static_cast<int>(num_val_) : def; }
    const std::string& as_string() const { return str_val_; }
    std::string as_string(const std::string& def) const { return is_string() ? str_val_ : def; }
    const Array& as_array() const { return arr_val_; }
    Array& as_array() {
        if (!is_array()) { type_ = Type::Array; arr_val_.clear(); }
        return arr_val_;
    }
    const Object& as_object() const { return obj_val_; }
    Object& as_object() {
        if (!is_object()) { type_ = Type::Object; obj_val_.clear(); }
        return obj_val_;
    }

    bool has(const std::string& key) const {
        return is_object() && obj_val_.find(key) != obj_val_.end();
    }

    const Json& get(const std::string& key) const {
        static const Json kNull;
        if (!is_object()) return kNull;
        auto it = obj_val_.find(key);
        return it != obj_val_.end() ? it->second : kNull;
    }

    Json& operator[](const std::string& key) {
        if (!is_object()) {
            type_ = Type::Object;
            obj_val_.clear();
        }
        return obj_val_[key];
    }

    void push_back(Json v) {
        if (!is_array()) {
            type_ = Type::Array;
            arr_val_.clear();
        }
        arr_val_.push_back(std::move(v));
    }

    // Pretty-print or compact JSON string
    std::string dump(int indent = 2) const {
        std::string out;
        dump_impl(out, indent, 0);
        return out;
    }

    // Parse JSON text (returns true on success)
    static bool parse(const std::string& text, Json& out, std::string* err = nullptr) {
        Parser p(text);
        if (!p.parse_value(out)) {
            if (err) *err = p.error;
            return false;
        }
        p.skip_ws();
        if (p.pos != p.src.size()) {
            if (err) *err = "Unexpected trailing characters";
            return false;
        }
        return true;
    }

private:
    Type type_;
    bool bool_val_;
    double num_val_;
    std::string str_val_;
    Array arr_val_;
    Object obj_val_;

    static void escape_string(const std::string& s, std::string& out) {
        out.push_back('"');
        for (unsigned char c : s) {
            switch (c) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\b': out += "\\b"; break;
                case '\f': out += "\\f"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (c < 0x20) {
                        char buf[8];
                        std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                        out += buf;
                    } else {
                        out.push_back(static_cast<char>(c));
                    }
            }
        }
        out.push_back('"');
    }

    void dump_impl(std::string& out, int indent, int depth) const {
        switch (type_) {
            case Type::Null: out += "null"; break;
            case Type::Bool: out += (bool_val_ ? "true" : "false"); break;
            case Type::Number: {
                char buf[64];
                if (std::floor(num_val_) == num_val_ && std::fabs(num_val_) < 9e15) {
                    std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(num_val_));
                } else {
                    std::snprintf(buf, sizeof(buf), "%.6g", num_val_);
                }
                out += buf;
                break;
            }
            case Type::String:
                escape_string(str_val_, out);
                break;
            case Type::Array: {
                out.push_back('[');
                if (!arr_val_.empty()) {
                    for (size_t i = 0; i < arr_val_.size(); ++i) {
                        if (i > 0) out.push_back(',');
                        if (indent > 0) {
                            out.push_back('\n');
                            out.append(static_cast<size_t>((depth + 1) * indent), ' ');
                        }
                        arr_val_[i].dump_impl(out, indent, depth + 1);
                    }
                    if (indent > 0) {
                        out.push_back('\n');
                        out.append(static_cast<size_t>(depth * indent), ' ');
                    }
                }
                out.push_back(']');
                break;
            }
            case Type::Object: {
                out.push_back('{');
                if (!obj_val_.empty()) {
                    size_t i = 0;
                    for (const auto& kv : obj_val_) {
                        if (i++ > 0) out.push_back(',');
                        if (indent > 0) {
                            out.push_back('\n');
                            out.append(static_cast<size_t>((depth + 1) * indent), ' ');
                        }
                        escape_string(kv.first, out);
                        out += (indent > 0) ? ": " : ":";
                        kv.second.dump_impl(out, indent, depth + 1);
                    }
                    if (indent > 0) {
                        out.push_back('\n');
                        out.append(static_cast<size_t>(depth * indent), ' ');
                    }
                }
                out.push_back('}');
                break;
            }
        }
    }

    struct Parser {
        const std::string& src;
        size_t pos = 0;
        std::string error;

        explicit Parser(const std::string& s) : src(s) {}

        void skip_ws() {
            while (pos < src.size()) {
                char c = src[pos];
                if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                    ++pos;
                } else if (c == '/' && pos + 1 < src.size() && src[pos + 1] == '/') {
                    // Allow // comments in user config files
                    pos += 2;
                    while (pos < src.size() && src[pos] != '\n') ++pos;
                } else {
                    break;
                }
            }
        }

        bool parse_value(Json& out) {
            skip_ws();
            if (pos >= src.size()) { error = "Unexpected EOF"; return false; }
            char c = src[pos];
            if (c == '{') return parse_object(out);
            if (c == '[') return parse_array(out);
            if (c == '"') {
                std::string s;
                if (!parse_string(s)) return false;
                out = Json(std::move(s));
                return true;
            }
            if (c == 't' && src.compare(pos, 4, "true") == 0) {
                pos += 4; out = Json(true); return true;
            }
            if (c == 'f' && src.compare(pos, 5, "false") == 0) {
                pos += 5; out = Json(false); return true;
            }
            if (c == 'n' && src.compare(pos, 4, "null") == 0) {
                pos += 4; out = Json(nullptr); return true;
            }
            if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
                return parse_number(out);
            }
            error = "Unexpected token";
            return false;
        }

        bool parse_string(std::string& out) {
            if (pos >= src.size() || src[pos] != '"') { error = "Expected '\"'"; return false; }
            ++pos;
            out.clear();
            while (pos < src.size()) {
                char c = src[pos++];
                if (c == '"') return true;
                if (c == '\\') {
                    if (pos >= src.size()) { error = "Unterminated escape"; return false; }
                    char e = src[pos++];
                    switch (e) {
                        case '"': out.push_back('"'); break;
                        case '\\': out.push_back('\\'); break;
                        case '/': out.push_back('/'); break;
                        case 'b': out.push_back('\b'); break;
                        case 'f': out.push_back('\f'); break;
                        case 'n': out.push_back('\n'); break;
                        case 'r': out.push_back('\r'); break;
                        case 't': out.push_back('\t'); break;
                        case 'u': {
                            if (pos + 4 > src.size()) { error = "Bad \\u escape"; return false; }
                            unsigned int code = 0;
                            for (int i = 0; i < 4; ++i) {
                                char h = src[pos++];
                                code <<= 4;
                                if (h >= '0' && h <= '9') code |= static_cast<unsigned int>(h - '0');
                                else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned int>(h - 'a' + 10);
                                else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned int>(h - 'A' + 10);
                                else { error = "Bad hex in \\u"; return false; }
                            }
                            if (code < 0x80) {
                                out.push_back(static_cast<char>(code));
                            } else if (code < 0x800) {
                                out.push_back(static_cast<char>(0xC0 | (code >> 6)));
                                out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                            } else {
                                out.push_back(static_cast<char>(0xE0 | (code >> 12)));
                                out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                                out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                            }
                            break;
                        }
                        default: error = "Unknown escape"; return false;
                    }
                } else {
                    out.push_back(c);
                }
            }
            error = "Unterminated string";
            return false;
        }

        bool parse_number(Json& out) {
            const char* start = src.c_str() + pos;
            char* end = nullptr;
            double v = std::strtod(start, &end);
            if (end == start) { error = "Invalid number"; return false; }
            pos = static_cast<size_t>(end - src.c_str());
            out = Json(v);
            return true;
        }

        bool parse_array(Json& out) {
            ++pos; // '['
            Json::Array arr;
            skip_ws();
            if (pos < src.size() && src[pos] == ']') {
                ++pos;
                out = Json(std::move(arr));
                return true;
            }
            while (pos < src.size()) {
                Json elem;
                if (!parse_value(elem)) return false;
                arr.push_back(std::move(elem));
                skip_ws();
                if (pos < src.size() && src[pos] == ',') {
                    ++pos;
                    continue;
                }
                if (pos < src.size() && src[pos] == ']') {
                    ++pos;
                    out = Json(std::move(arr));
                    return true;
                }
                error = "Expected ',' or ']'";
                return false;
            }
            error = "Unterminated array";
            return false;
        }

        bool parse_object(Json& out) {
            ++pos; // '{'
            Json::Object obj;
            skip_ws();
            if (pos < src.size() && src[pos] == '}') {
                ++pos;
                out = Json(std::move(obj));
                return true;
            }
            while (pos < src.size()) {
                skip_ws();
                std::string key;
                if (!parse_string(key)) return false;
                skip_ws();
                if (pos >= src.size() || src[pos] != ':') { error = "Expected ':'"; return false; }
                ++pos;
                Json val;
                if (!parse_value(val)) return false;
                obj[std::move(key)] = std::move(val);
                skip_ws();
                if (pos < src.size() && src[pos] == ',') {
                    ++pos;
                    continue;
                }
                if (pos < src.size() && src[pos] == '}') {
                    ++pos;
                    out = Json(std::move(obj));
                    return true;
                }
                error = "Expected ',' or '}'";
                return false;
            }
            error = "Unterminated object";
            return false;
        }
    };
};

} // namespace fr
