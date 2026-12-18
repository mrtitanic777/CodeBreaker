// translate/backends/l2_kit.cpp -- see l2_kit.hpp.

#include "translate/backends/l2_kit.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <format>

namespace cb::translate::backends::l2_kit {

void decline(const std::string& why) { throw Decline(why); }

const ir::ClassType* class_type_of(const ir::TypeP& type) { return type ? std::get_if<ir::ClassType>(&type->body) : nullptr; }
const ir::PrimType* prim_of(const ir::TypeP& type) { return type ? std::get_if<ir::PrimType>(&type->body) : nullptr; }
bool is_void(const ir::TypeP& type) { return !type || std::holds_alternative<ir::VoidType>(type->body); }
bool is_string(const ir::TypeP& type) {
    const ir::ClassType* c = class_type_of(type);
    return c != nullptr && (c->name == "System.String" || c->name == "java.lang.String");
}

std::string sanitized(const std::string& qname) {
    std::string out;
    for (const char c : qname) out += (std::isalnum(static_cast<unsigned char>(c)) || c == '_') ? c : '_';
    return out;
}

const std::vector<std::pair<std::string, std::string>>& library_exceptions() {
    static const std::vector<std::pair<std::string, std::string>> table = {
        {"java.lang.Throwable", ""},
        {"java.lang.Exception", "java.lang.Throwable"},
        {"java.lang.RuntimeException", "java.lang.Exception"},
        {"java.lang.IllegalArgumentException", "java.lang.RuntimeException"},
        {"java.lang.IllegalStateException", "java.lang.RuntimeException"},
        {"java.lang.ArithmeticException", "java.lang.RuntimeException"},
        {"java.lang.UnsupportedOperationException", "java.lang.RuntimeException"},
        {"System.Exception", ""},
        {"System.InvalidOperationException", "System.Exception"},
        {"System.ArgumentException", "System.Exception"}};
    return table;
}
bool is_exception_name(const std::string& qname) {
    for (const auto& [name, parent] : library_exceptions())
        if (name == qname) return true;
    return false;
}

bool is_root_class(std::string_view qname) {
    return qname == "java.lang.Object" || qname == "System.Object" || qname == "System.ValueType" || qname == "java.lang.Record";
}

const ir::Node* strip_paren(const ir::Node* node) {
    while (const auto* p = ir::get<ir::Paren>(node)) node = p->x;
    return node;
}

bool has_mod(const std::vector<std::string>& mods, std::string_view mod) { return std::ranges::find(mods, mod) != mods.end(); }

namespace {

// The escapes every quoted form shares; false for a character it leaves to the caller.
bool common_escape(std::uint32_t cp, std::string& out) {
    switch (cp) {
        case '\\': out += "\\\\"; return true;
        case '"': out += "\\\""; return true;
        case '\n': out += "\\n"; return true;
        case '\r': out += "\\r"; return true;
        case '\t': out += "\\t"; return true;
        default: return false;
    }
}

}  // namespace

std::string utf8_quoted(std::string_view s, const std::function<std::string(std::uint32_t)>& control) {
    std::string out = "\"";
    std::size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const std::size_t len = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC2 ? 2 : 0;
        if (len == 0 || i + len > s.size()) throw Decline("a string that is not valid text");
        std::uint32_t cp = len == 1 ? c : c & (0xFFu >> (len + 1));
        for (std::size_t k = 1; k < len; ++k) {
            const unsigned char cc = static_cast<unsigned char>(s[i + k]);
            if ((cc & 0xC0) != 0x80) throw Decline("a string that is not valid text");
            cp = (cp << 6) | (cc & 0x3F);
        }
        if (cp >= 0xD800 && cp <= 0xDFFF) throw Decline("a string with a lone surrogate");
        i += len;
        if (common_escape(cp, out)) continue;
        if (cp < 0x20 || cp == 0x7F) out += control(cp);
        else out.append(s.substr(i - len, len));
    }
    out += '"';
    return out;
}

std::string byte_quoted(std::string_view s, std::string_view prefix) {
    std::string out = std::string(prefix) + "\"";
    std::size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        std::uint32_t cp = c;
        std::size_t len = 1;
        if (c >= 0xC2 && c < 0xE0 && i + 1 < s.size()) {
            cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3Fu);
            len = 2;
        } else if (c >= 0x80) {
            throw Decline("a string literal that is not bytes");
        }
        i += len;
        if (common_escape(cp, out)) continue;
        if (cp < 0x20 || cp >= 0x7F) out += std::format("\\x{:02x}", cp);
        else out.push_back(static_cast<char>(cp));
    }
    out += '"';
    return out;
}

std::string shortest_float(double value, bool single) {
    char buf[64];
    const auto res = single ? std::to_chars(buf, buf + sizeof buf, static_cast<float>(value)) : std::to_chars(buf, buf + sizeof buf, value);
    std::string s(buf, res.ptr);
    if (s.find('.') == std::string::npos && s.find('e') == std::string::npos) s += ".0";
    return s;
}

}  // namespace cb::translate::backends::l2_kit
