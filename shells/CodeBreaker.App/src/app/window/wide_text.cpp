// app/window/wide_text.cpp -- UTF-8 to wide text and back (painter.hpp). What is not valid UTF-8 becomes U+FFFD.
#include <cstdint>

#include "app/window/painter.hpp"

namespace cb::app::window {

namespace {

constexpr std::uint32_t kNotText = 0xFFFD;
constexpr bool kPairs = sizeof(wchar_t) == 2;   // a character past U+FFFF is two units

// The character at `at`, which moves past it.
std::uint32_t next_of(const std::string& text, std::size_t& at) {
    const auto byte = [&](std::size_t i) { return static_cast<std::uint32_t>(static_cast<unsigned char>(text[i])); };
    const std::uint32_t first = byte(at++);
    if (first < 0x80) return first;
    const std::size_t more = first >= 0xF0 && first < 0xF5 ? 3 : first >= 0xE0 && first < 0xF0 ? 2 : first >= 0xC2 && first < 0xE0 ? 1 : 0;
    if (more == 0) return kNotText;
    std::uint32_t code = first & (0x3Fu >> more);
    for (std::size_t i = 0; i < more; ++i) {
        if (at >= text.size() || (byte(at) & 0xC0) != 0x80) return kNotText;
        code = code << 6 | (byte(at++) & 0x3F);
    }
    const bool shortest = code >= (more == 1 ? 0x80u : more == 2 ? 0x800u : 0x10000u);
    return shortest && code <= 0x10FFFF && (code < 0xD800 || code > 0xDFFF) ? code : kNotText;
}

}  // namespace

std::wstring widen(const std::string& utf8) {
    std::wstring out;
    out.reserve(utf8.size());
    for (std::size_t at = 0; at < utf8.size();) {
        const std::uint32_t code = next_of(utf8, at);
        if (kPairs && code > 0xFFFF) {
            out += static_cast<wchar_t>(0xD800 + ((code - 0x10000) >> 10));
            out += static_cast<wchar_t>(0xDC00 + ((code - 0x10000) & 0x3FF));
        } else out += static_cast<wchar_t>(code);
    }
    return out;
}

std::string narrow(const std::wstring& wide) {
    std::string out;
    out.reserve(wide.size());
    for (std::size_t i = 0; i < wide.size(); ++i) {
        std::uint32_t code = static_cast<std::uint32_t>(wide[i]);
        if (kPairs && code >= 0xD800 && code < 0xDC00 && i + 1 < wide.size()) {
            const std::uint32_t second = static_cast<std::uint32_t>(wide[i + 1]);
            if (second >= 0xDC00 && second < 0xE000) {
                code = 0x10000 + ((code - 0xD800) << 10) + (second - 0xDC00);
                ++i;
            }
        }
        if ((code >= 0xD800 && code < 0xE000) || code > 0x10FFFF) code = kNotText;
        if (code < 0x80) out += static_cast<char>(code);
        else if (code < 0x800) {
            out += static_cast<char>(0xC0 | code >> 6);
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else if (code < 0x10000) {
            out += static_cast<char>(0xE0 | code >> 12);
            out += static_cast<char>(0x80 | (code >> 6 & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | code >> 18);
            out += static_cast<char>(0x80 | (code >> 12 & 0x3F));
            out += static_cast<char>(0x80 | (code >> 6 & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
    }
    return out;
}

}  // namespace cb::app::window
