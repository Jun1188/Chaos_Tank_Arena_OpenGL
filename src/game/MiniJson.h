#pragma once
// Minimal JSON value, parser and writer for the live editor protocol (docs/editor/LIVE_PROTOCOL.md).
// Header-only, no dependencies. Shared by the game (namespace game) and tools/editor.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace game::json
{
struct Value
{
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type{Type::Null};
    bool b{false};
    double n{0.0};
    std::string s;
    std::vector<Value> arr;
    std::vector<std::pair<std::string, Value>> obj; // keeps insertion order

    Value() = default;
    Value(bool v) : type(Type::Bool), b(v) {}
    Value(int v) : type(Type::Number), n(v) {}
    Value(float v) : type(Type::Number), n(v) {}
    Value(double v) : type(Type::Number), n(v) {}
    Value(const char* v) : type(Type::String), s(v) {}
    Value(std::string v) : type(Type::String), s(std::move(v)) {}

    static Value array() { Value v; v.type = Type::Array; return v; }
    static Value object() { Value v; v.type = Type::Object; return v; }

    bool isNull() const { return type == Type::Null; }
    bool isObject() const { return type == Type::Object; }
    bool isArray() const { return type == Type::Array; }
    bool isNumber() const { return type == Type::Number; }
    bool isString() const { return type == Type::String; }
    bool isBool() const { return type == Type::Bool; }

    const Value* find(std::string_view key) const
    {
        if (type != Type::Object)
            return nullptr;
        for (const auto& [k, v] : obj)
            if (k == key)
                return &v;
        return nullptr;
    }
    Value& operator[](std::string_view key)
    {
        if (type != Type::Object) { *this = object(); }
        for (auto& [k, v] : obj)
            if (k == key)
                return v;
        obj.emplace_back(std::string(key), Value{});
        return obj.back().second;
    }
    void push(Value v)
    {
        if (type != Type::Array) { *this = array(); }
        arr.push_back(std::move(v));
    }

    double num(std::string_view key, double fallback) const
    {
        const Value* v = find(key);
        return v && v->isNumber() ? v->n : fallback;
    }
    bool flag(std::string_view key, bool fallback) const
    {
        const Value* v = find(key);
        return v && v->isBool() ? v->b : fallback;
    }
    std::string str(std::string_view key, std::string fallback = {}) const
    {
        const Value* v = find(key);
        return v && v->isString() ? v->s : fallback;
    }
};

namespace detail
{
struct Parser
{
    std::string_view t;
    size_t i{0};
    bool ok{true};

    void ws()
    {
        while (i < t.size() && (t[i] == ' ' || t[i] == '\n' || t[i] == '\r' || t[i] == '\t'))
            ++i;
    }
    bool eat(char c)
    {
        ws();
        if (i < t.size() && t[i] == c) { ++i; return true; }
        return false;
    }
    static void appendUtf8(std::string& out, unsigned cp)
    {
        if (cp < 0x80) out += char(cp);
        else if (cp < 0x800) { out += char(0xC0 | (cp >> 6)); out += char(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { out += char(0xE0 | (cp >> 12)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F)); }
        else { out += char(0xF0 | (cp >> 18)); out += char(0x80 | ((cp >> 12) & 0x3F)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F)); }
    }
    unsigned hex4()
    {
        if (i + 4 > t.size()) { ok = false; return 0; }
        unsigned v = 0;
        for (int k = 0; k < 4; ++k)
        {
            const char c = t[i++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= unsigned(c - '0');
            else if (c >= 'a' && c <= 'f') v |= unsigned(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= unsigned(c - 'A' + 10);
            else { ok = false; return 0; }
        }
        return v;
    }
    std::string string()
    {
        std::string out;
        if (!eat('"')) { ok = false; return out; }
        while (i < t.size() && t[i] != '"')
        {
            char c = t[i++];
            if (c != '\\') { out += c; continue; }
            if (i >= t.size()) { ok = false; return out; }
            c = t[i++];
            switch (c)
            {
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'r': out += '\r'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'u':
            {
                unsigned cp = hex4();
                if (cp >= 0xD800 && cp < 0xDC00 && i + 6 <= t.size() && t[i] == '\\' && t[i + 1] == 'u')
                {
                    i += 2;
                    const unsigned lo = hex4();
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                }
                appendUtf8(out, cp);
                break;
            }
            default: out += c; break;
            }
        }
        if (i >= t.size()) { ok = false; return out; }
        ++i; // closing quote
        return out;
    }
    Value value(int depth = 0)
    {
        ws();
        if (depth > 64 || i >= t.size()) { ok = false; return {}; }
        const char c = t[i];
        if (c == '{')
        {
            ++i;
            Value v = Value::object();
            if (eat('}')) return v;
            do
            {
                std::string key = string();
                if (!ok || !eat(':')) { ok = false; return {}; }
                v.obj.emplace_back(std::move(key), value(depth + 1));
                if (!ok) return {};
            } while (eat(','));
            if (!eat('}')) ok = false;
            return v;
        }
        if (c == '[')
        {
            ++i;
            Value v = Value::array();
            if (eat(']')) return v;
            do
            {
                v.arr.push_back(value(depth + 1));
                if (!ok) return {};
            } while (eat(','));
            if (!eat(']')) ok = false;
            return v;
        }
        if (c == '"') return Value{string()};
        if (t.substr(i, 4) == "true") { i += 4; return Value{true}; }
        if (t.substr(i, 5) == "false") { i += 5; return Value{false}; }
        if (t.substr(i, 4) == "null") { i += 4; return Value{}; }
        // number
        const std::string num(t.substr(i, std::min<size_t>(64, t.size() - i)));
        char* end = nullptr;
        const double d = std::strtod(num.c_str(), &end);
        if (end == num.c_str()) { ok = false; return {}; }
        i += size_t(end - num.c_str());
        return Value{d};
    }
};

inline void escape(std::string& out, const std::string& s)
{
    out += '"';
    for (const char c : s)
    {
        switch (c)
        {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20)
            {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", unsigned(c));
                out += buf;
            }
            else
                out += c;
        }
    }
    out += '"';
}

inline void dump(std::string& out, const Value& v, int indent, int level)
{
    const auto newline = [&](int lv) {
        if (indent <= 0) return;
        out += '\n';
        out.append(size_t(indent * lv), ' ');
    };
    switch (v.type)
    {
    case Value::Type::Null: out += "null"; break;
    case Value::Type::Bool: out += v.b ? "true" : "false"; break;
    case Value::Type::Number:
    {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.6g", v.n);
        out += buf;
        break;
    }
    case Value::Type::String: escape(out, v.s); break;
    case Value::Type::Array:
        out += '[';
        for (size_t k = 0; k < v.arr.size(); ++k)
        {
            if (k) out += ',';
            newline(level + 1);
            dump(out, v.arr[k], indent, level + 1);
        }
        if (!v.arr.empty()) newline(level);
        out += ']';
        break;
    case Value::Type::Object:
        out += '{';
        for (size_t k = 0; k < v.obj.size(); ++k)
        {
            if (k) out += ',';
            newline(level + 1);
            escape(out, v.obj[k].first);
            out += indent > 0 ? ": " : ":";
            dump(out, v.obj[k].second, indent, level + 1);
        }
        if (!v.obj.empty()) newline(level);
        out += '}';
        break;
    }
}
} // namespace detail

// Returns false and leaves `out` untouched on malformed input. Accepts a leading UTF-8 BOM.
inline bool parse(std::string_view text, Value& out)
{
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF
        && static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF)
        text.remove_prefix(3);
    detail::Parser p{text};
    Value v = p.value();
    p.ws();
    if (!p.ok || p.i != text.size())
        return false;
    out = std::move(v);
    return true;
}

inline std::string dump(const Value& v, int indent = 2)
{
    std::string out;
    detail::dump(out, v, indent, 0);
    return out;
}
} // namespace game::json
