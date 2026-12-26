// Minimal JSON DOM with ordered object keys: enough for Edge bookmarks,
// VS Code workspace.json and Winc state.json, plus round-tripping writes.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct Json {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<Json> array;
    std::vector<std::pair<std::string, Json>> object;

    bool is_object() const { return type == Type::Object; }
    bool is_array() const { return type == Type::Array; }
    bool is_string() const { return type == Type::String; }
    bool is_number() const { return type == Type::Number; }
    bool is_null() const { return type == Type::Null; }

    static Json make_object() { Json j; j.type = Type::Object; return j; }
    static Json make_array() { Json j; j.type = Type::Array; return j; }
    static Json make_string(std::string s) { Json j; j.type = Type::String; j.string = std::move(s); return j; }
    static Json make_number(double n) { Json j; j.type = Type::Number; j.number = n; return j; }
    static Json make_bool(bool b) { Json j; j.type = Type::Bool; j.boolean = b; return j; }

    const Json* get(std::string_view key) const {
        if (type != Type::Object) return nullptr;
        for (const auto& [k, v] : object) if (k == key) return &v;
        return nullptr;
    }
    Json* get(std::string_view key) {
        if (type != Type::Object) return nullptr;
        for (auto& [k, v] : object) if (k == key) return &v;
        return nullptr;
    }
    // Ensures the object owns `key` and returns a mutable reference to it.
    Json& set(std::string key, Json value) {
        if (type != Type::Object) { type = Type::Object; object.clear(); }
        for (auto& [k, v] : object) {
            if (k == key) { v = std::move(value); return v; }
        }
        object.emplace_back(std::move(key), std::move(value));
        return object.back().second;
    }
    void push(Json value) {
        if (type != Type::Array) { type = Type::Array; array.clear(); }
        array.push_back(std::move(value));
    }

    std::string as_string(std::string_view fallback = "") const {
        if (type == Type::String) return string;
        if (type == Type::Number) {
            char buf[64];
            if (std::floor(number) == number && std::fabs(number) < 9e15)
                std::snprintf(buf, sizeof buf, "%lld", (long long)number);
            else
                std::snprintf(buf, sizeof buf, "%.15g", number);
            return buf;
        }
        return std::string(fallback);
    }
    double as_number(double fallback = 0.0) const {
        if (type == Type::Number) return number;
        if (type == Type::String) {
            char* end = nullptr;
            double v = std::strtod(string.c_str(), &end);
            if (end && end != string.c_str()) return v;
        }
        return fallback;
    }
    long long as_i64(long long fallback = 0) const {
        if (type == Type::Number) return (long long)number;
        if (type == Type::String) {
            char* end = nullptr;
            long long v = std::strtoll(string.c_str(), &end, 10);
            if (end && end != string.c_str()) return v;
        }
        return fallback;
    }
    bool as_bool(bool fallback = false) const {
        if (type == Type::Bool) return boolean;
        return fallback;
    }

    // ------------------------------------------------------------ parsing
    static bool parse(std::string_view text, Json& out) {
        Parser p{text};
        if (!p.parse_value(out, 0)) return false;
        p.skip_ws();
        return true;
    }

    // ------------------------------------------------------------ serialisation
    std::string dump() const {
        std::string out;
        dump_into(out);
        return out;
    }

    static std::string escape(std::string_view s) {
        std::string out;
        out.reserve(s.size() + 8);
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
                        std::snprintf(buf, sizeof buf, "\\u%04x", c);
                        out += buf;
                    } else {
                        out.push_back((char)c);
                    }
            }
        }
        out.push_back('"');
        return out;
    }

private:
    struct Parser {
        std::string_view t;
        size_t i = 0;
        void skip_ws() {
            while (i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == '\n' || t[i] == '\r')) i++;
        }
        bool literal(std::string_view lit) {
            if (t.substr(i, lit.size()) != lit) return false;
            i += lit.size();
            return true;
        }
        bool parse_value(Json& out, int depth) {
            if (depth > 200) return false;
            skip_ws();
            if (i >= t.size()) return false;
            char c = t[i];
            if (c == '{') return parse_object(out, depth);
            if (c == '[') return parse_array(out, depth);
            if (c == '"') { out.type = Type::String; return parse_string(out.string); }
            if (c == 't') { out = make_bool(true); return literal("true"); }
            if (c == 'f') { out = make_bool(false); return literal("false"); }
            if (c == 'n') { out = Json(); return literal("null"); }
            return parse_number(out);
        }
        bool parse_number(Json& out) {
            size_t start = i;
            if (i < t.size() && (t[i] == '-' || t[i] == '+')) i++;
            bool digits = false;
            while (i < t.size() && ((t[i] >= '0' && t[i] <= '9') || t[i] == '.' || t[i] == 'e' || t[i] == 'E' || t[i] == '+' || t[i] == '-')) {
                if (t[i] >= '0' && t[i] <= '9') digits = true;
                i++;
            }
            if (!digits) return false;
            std::string num(t.substr(start, i - start));
            out.type = Type::Number;
            out.number = std::strtod(num.c_str(), nullptr);
            return true;
        }
        static void append_utf8(std::string& out, uint32_t cp) {
            if (cp <= 0x7F) out.push_back((char)cp);
            else if (cp <= 0x7FF) { out.push_back((char)(0xC0 | (cp >> 6))); out.push_back((char)(0x80 | (cp & 0x3F))); }
            else if (cp <= 0xFFFF) { out.push_back((char)(0xE0 | (cp >> 12))); out.push_back((char)(0x80 | ((cp >> 6) & 0x3F))); out.push_back((char)(0x80 | (cp & 0x3F))); }
            else { out.push_back((char)(0xF0 | (cp >> 18))); out.push_back((char)(0x80 | ((cp >> 12) & 0x3F))); out.push_back((char)(0x80 | ((cp >> 6) & 0x3F))); out.push_back((char)(0x80 | (cp & 0x3F))); }
        }
        bool hex4(uint32_t& v) {
            if (i + 4 > t.size()) return false;
            v = 0;
            for (int k = 0; k < 4; k++) {
                char c = t[i + k];
                v <<= 4;
                if (c >= '0' && c <= '9') v |= (uint32_t)(c - '0');
                else if (c >= 'a' && c <= 'f') v |= (uint32_t)(c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') v |= (uint32_t)(c - 'A' + 10);
                else return false;
            }
            i += 4;
            return true;
        }
        bool parse_string(std::string& out) {
            if (i >= t.size() || t[i] != '"') return false;
            i++;
            out.clear();
            while (i < t.size()) {
                char c = t[i++];
                if (c == '"') return true;
                if (c != '\\') { out.push_back(c); continue; }
                if (i >= t.size()) return false;
                char e = t[i++];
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
                        uint32_t cp = 0;
                        if (!hex4(cp)) return false;
                        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < t.size() && t[i] == '\\' && t[i + 1] == 'u') {
                            i += 2;
                            uint32_t low = 0;
                            if (!hex4(low)) return false;
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                        }
                        append_utf8(out, cp);
                        break;
                    }
                    default: return false;
                }
            }
            return false;
        }
        bool parse_array(Json& out, int depth) {
            out.type = Type::Array;
            out.array.clear();
            i++;
            skip_ws();
            if (i < t.size() && t[i] == ']') { i++; return true; }
            while (i < t.size()) {
                Json v;
                if (!parse_value(v, depth + 1)) return false;
                out.array.push_back(std::move(v));
                skip_ws();
                if (i >= t.size()) return false;
                if (t[i] == ',') { i++; continue; }
                if (t[i] == ']') { i++; return true; }
                return false;
            }
            return false;
        }
        bool parse_object(Json& out, int depth) {
            out.type = Type::Object;
            out.object.clear();
            i++;
            skip_ws();
            if (i < t.size() && t[i] == '}') { i++; return true; }
            while (i < t.size()) {
                skip_ws();
                std::string key;
                if (!parse_string(key)) return false;
                skip_ws();
                if (i >= t.size() || t[i] != ':') return false;
                i++;
                Json v;
                if (!parse_value(v, depth + 1)) return false;
                out.object.emplace_back(std::move(key), std::move(v));
                skip_ws();
                if (i >= t.size()) return false;
                if (t[i] == ',') { i++; continue; }
                if (t[i] == '}') { i++; return true; }
                return false;
            }
            return false;
        }
    };

    void dump_into(std::string& out) const {
        switch (type) {
            case Type::Null: out += "null"; break;
            case Type::Bool: out += boolean ? "true" : "false"; break;
            case Type::Number: {
                char buf[64];
                if (std::floor(number) == number && std::fabs(number) < 9e15)
                    std::snprintf(buf, sizeof buf, "%lld", (long long)number);
                else
                    std::snprintf(buf, sizeof buf, "%.15g", number);
                out += buf;
                break;
            }
            case Type::String: out += escape(string); break;
            case Type::Array:
                out.push_back('[');
                for (size_t k = 0; k < array.size(); k++) {
                    if (k) out.push_back(',');
                    array[k].dump_into(out);
                }
                out.push_back(']');
                break;
            case Type::Object:
                out.push_back('{');
                for (size_t k = 0; k < object.size(); k++) {
                    if (k) out.push_back(',');
                    out += escape(object[k].first);
                    out.push_back(':');
                    object[k].second.dump_into(out);
                }
                out.push_back('}');
                break;
        }
    }
};
