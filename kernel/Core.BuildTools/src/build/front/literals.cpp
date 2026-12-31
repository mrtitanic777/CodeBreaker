#include "build/front/literals.hpp"

#include <charconv>
#include <format>
#include <string>

namespace cb::build::front {
namespace {

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

int digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    const char l = lower(c);
    return l >= 'a' && l <= 'f' ? l - 'a' + 10 : 99;
}

// The wide character of a byte in the code page of Western Windows (1252). Visual C++ asks the Windows it runs on; ours gives the same everywhere.
unsigned from_code_page(unsigned byte) {
    static constexpr std::uint16_t others[32] = {0x20AC, 0x81, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160, 0x2039, 0x152, 0x8D, 0x17D, 0x8F,
                                                 0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x2DC, 0x2122, 0x161, 0x203A, 0x153, 0x9D, 0x17E, 0x178};
    return byte >= 0x80 && byte < 0xA0 ? others[byte - 0x80] : byte;
}

Number wrong(Unit& unit, Position at, int number, std::string text) {
    unit.diagnostics.error(at, number, std::move(text));
    return {.type = TypeKind::Error};
}

Number read_floating(Unit& unit, std::string_view text, Position at) {
    Number n;
    n.type = TypeKind::Double;
    std::string_view digits = text;
    if (const char last = lower(digits.back()); last == 'f' || last == 'l') {
        n.type = last == 'f' ? TypeKind::Float : TypeKind::LongDouble;
        digits.remove_suffix(1);
    }
    double value = 0;
    const auto [end, fault] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
    const bool is_beyond_double = fault == std::errc::result_out_of_range;      // (too large, or so small that it is 0)
    if ((fault != std::errc() && !is_beyond_double) || end != digits.data() + digits.size()) return wrong(unit, at, 2021, "expected exponent value, not '" + std::string(end, digits.data() + digits.size()) + "'");
    n.floating = is_beyond_double || (n.type == TypeKind::LongDouble && unit.target.is_16()) ? Real::read(digits) : Real(value);
    if (n.type == TypeKind::Float) n.floating = Real(static_cast<double>(n.floating.to_float()));
    else if (n.type == TypeKind::Double || !unit.target.is_16()) n.floating = Real(n.floating.to_double());
    if (n.floating.is_infinite()) return wrong(unit, at, 2177, "constant too big");
    return n;
}

struct Suffix {
    bool is_unsigned = false, is_long = false, is_wrong = false;
    int bits = 0;       // i64 and so on
};
// LL is of no compiler of Microsoft's before 7.1; it is taken where `long long` is.
Suffix read_suffix(std::string_view s, bool takes_long_long) {
    Suffix out;
    while (!s.empty() && !out.is_wrong) {
        const char c = lower(s.front());
        if (c == 'u' && !out.is_unsigned) {
            out.is_unsigned = true;
            s.remove_prefix(1);
        } else if (c == 'l' && takes_long_long && s.size() > 1 && s[0] == s[1] && !out.is_long) {
            out.is_long = true;
            out.bits = 64;
            s.remove_prefix(2);
        } else if (c == 'l' && !out.is_long) {
            out.is_long = true;
            s.remove_prefix(1);
        } else if (c == 'i' && !out.is_long) {
            const std::string_view bits = s.substr(1);
            out.bits = bits == "8" ? 8 : bits == "16" ? 16 : bits == "32" ? 32 : bits == "64" ? 64 : 0;
            out.is_wrong = out.bits == 0;
            s = {};
        } else {
            out.is_wrong = true;
        }
    }
    return out;
}

}  // namespace

Number read_number(Unit& unit, std::string_view text, Position at) {
    const bool is_hex = text.size() > 1 && text[0] == '0' && lower(text[1]) == 'x';
    if (!is_hex && text.find_first_of(".eE") != std::string_view::npos) return read_floating(unit, text, at);

    const unsigned base = is_hex ? 16 : text[0] == '0' ? 8 : 10;
    std::size_t i = is_hex ? 2 : 0;
    const std::size_t first = i;
    std::uint64_t value = 0;
    bool too_big = false;
    for (; i < text.size() && digit(text[i]) < static_cast<int>(base == 16 ? 16 : 10); ++i) {
        const auto d = static_cast<unsigned>(digit(text[i]));
        if (d >= base) return wrong(unit, at, 2041, std::format("illegal digit '{}' for base '8'", text[i]));
        too_big = too_big || value > (UINT64_MAX - d) / base;
        value = value * base + d;
    }
    if (is_hex && i == first) return wrong(unit, at, 2153, "hex constants must have at least one hex digit");
    Suffix suffix = read_suffix(text.substr(i), !unit.target.is_16());
    if (suffix.is_wrong || (unit.target.is_16() && text.substr(i).find_first_of("iI") != std::string_view::npos)) return wrong(unit, at, 2059, "syntax error : 'bad suffix on number'");
    // (32 bits: one that needs more is an __int64, whatever stands behind it: measured with Visual C++ 2.0 and 4.0)
    if (value > UINT32_MAX && !unit.target.is_16()) suffix.bits = 64;
    // (/Gz is no switch of the 16-bit compiler: a module's rebuild gives it, whose C has numbers of eight bytes)
    if (value > UINT32_MAX && unit.target.is_16() && unit.target.convention == Convention::Stdcall) suffix.bits = 64;
    if (too_big || (value > UINT32_MAX && suffix.bits != 64)) return wrong(unit, at, 2177, "constant too big");

    Number n;
    n.integer = value;
    if (suffix.bits == 64) {
        n.type = suffix.is_unsigned || value > INT64_MAX ? TypeKind::UnsignedInt64 : TypeKind::Int64;
        return n;
    }
    if (suffix.bits != 0) {
        const TypeKind kinds[] = {suffix.bits == 8 ? TypeKind::Char : suffix.bits == 16 ? TypeKind::Short : TypeKind::Int, suffix.bits == 8 ? TypeKind::UnsignedChar : suffix.bits == 16 ? TypeKind::UnsignedShort : TypeKind::UnsignedInt};
        n.type = kinds[suffix.is_unsigned ? 1 : 0];
        return n;
    }
    // The first type it fits; a decimal one becomes unsigned only when no other holds it.
    const std::uint64_t int_max = unit.target.is_16() ? INT16_MAX : INT32_MAX, unsigned_max = unit.target.is_16() ? UINT16_MAX : UINT32_MAX;
    if (!suffix.is_long && !suffix.is_unsigned && value <= int_max) n.type = TypeKind::Int;
    else if (!suffix.is_long && (suffix.is_unsigned || base != 10) && value <= unsigned_max) n.type = TypeKind::UnsignedInt;
    else if (!suffix.is_unsigned && value <= INT32_MAX) n.type = TypeKind::Long;
    else n.type = TypeKind::UnsignedLong;
    return n;
}

Characters read_characters(Unit& unit, std::string_view text, Position at) {
    Characters out;
    if (text.starts_with('L')) {
        out.is_wide = true;
        text.remove_prefix(1);
    }
    text = text.substr(1, text.size() - 2);
    const auto put_one = [&](unsigned value) {
        out.bytes += static_cast<char>(value & 0xFF);
        if (out.is_wide) out.bytes += static_cast<char>(value >> 8 & 0xFF);
    };
    // Measured, for L"\x83", L"\203" and the byte itself: 1.52c widens each byte as it is, and an escape beyond FFh is two characters, the high byte
    // first; 2.0 and 4.0 take one up to FFh through the code page, and a larger one is the character.
    const auto put = [&](unsigned value) {
        if (!out.is_wide) return put_one(value);
        if (!unit.target.is_16()) return put_one(value <= 0xFF ? from_code_page(value) : value);
        if (value > 0xFF) put_one(value >> 8);
        put_one(value & 0xFF);
    };
    const unsigned most = out.is_wide ? 0xFFFF : 0xFF;
    for (std::size_t i = 0; i < text.size();) {
        const char c = text[i++];
        if (c != '\\' || i == text.size()) {
            put(static_cast<unsigned char>(c));
            continue;
        }
        const char e = text[i++];
        switch (e) {
        case 'n': put('\n'); break;
        case 't': put('\t'); break;
        case 'v': put('\v'); break;
        case 'b': put('\b'); break;
        case 'r': put('\r'); break;
        case 'f': put('\f'); break;
        case 'a': put('\a'); break;
        case 'x': {
            unsigned value = 0;
            const std::size_t first = i;
            bool too_big = false;
            for (; i < text.size() && digit(text[i]) < 16; ++i) {
                value = value * 16 + static_cast<unsigned>(digit(text[i]));
                too_big = too_big || value > most;
                value &= 0xFFFF;
            }
            if (i == first) unit.diagnostics.error(at, 2153, "hex constants must have at least one hex digit");
            if (too_big) unit.diagnostics.error(at, 2022, "'" + std::to_string(value) + "' : too big for character");
            put(value);
            break;
        }
        case '0': case '1': case '2': case '3': case '4': case '5': case '6': case '7': {
            unsigned value = static_cast<unsigned>(e - '0');
            for (int n = 0; n < 2 && i < text.size() && text[i] >= '0' && text[i] <= '7'; ++n) value = value * 8 + static_cast<unsigned>(text[i++] - '0');
            if (value > most) unit.diagnostics.error(at, 2022, "'" + std::to_string(value) + "' : too big for character");
            put(value);
            break;
        }
        default:
            if (e != '\\' && e != '\'' && e != '"' && e != '?') unit.diagnostics.warning(at, 4129, 4, std::string("'") + e + "' : unrecognized character escape sequence");
            put(static_cast<unsigned char>(e));
            break;
        }
    }
    return out;
}

std::int64_t value_of(Unit& unit, const Characters& c, Position at) {
    if (c.bytes.empty()) {
        unit.diagnostics.error(at, 2137, "empty character constant");
        return 0;
    }
    const auto byte = [&](std::size_t i) { return static_cast<std::uint32_t>(static_cast<unsigned char>(c.bytes[i])); };
    if (c.is_wide) return static_cast<std::int64_t>(byte(0) | byte(1) << 8);
    if (c.bytes.size() == 1) return unit.target.char_is_unsigned ? static_cast<std::int64_t>(byte(0)) : static_cast<std::int64_t>(static_cast<signed char>(c.bytes[0]));
    if (c.bytes.size() > static_cast<std::size_t>(unit.target.int_size())) {
        unit.diagnostics.error(at, 2015, "too many characters in constant");
        return 0;
    }
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < c.bytes.size(); ++i) value = value << 8 | byte(i);
    return unit.target.is_16() ? static_cast<std::int64_t>(static_cast<std::int16_t>(value)) : static_cast<std::int64_t>(static_cast<std::int32_t>(value));
}

}  // namespace cb::build::front
