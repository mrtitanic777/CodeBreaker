// MENU, MENUEX and ACCELERATORS.
#include <algorithm>
#include <array>

#include "build/rc/data.hpp"
#include "build/rc/statements.hpp"
#include "core/text.hpp"

namespace cb::build::rc {
namespace {

struct Option {
    std::string_view word;
    std::uint16_t bits;
};
constexpr std::array<Option, 8> kMenuOptions{{{"GRAYED", 0x01}, {"INACTIVE", 0x02}, {"BITMAP", 0x04}, {"CHECKED", 0x08}, {"MENUBARBREAK", 0x20}, {"MENUBREAK", 0x40},
                                              {"OWNERDRAW", 0x100}, {"HELP", 0x4000}}};
constexpr std::array<Option, 5> kKeyOptions{{{"VIRTKEY", 0x01}, {"NOINVERT", 0x02}, {"SHIFT", 0x04}, {"CONTROL", 0x08}, {"ALT", 0x10}}};
constexpr std::uint16_t kPopup = 0x10, kLast = 0x80, kVirtual = 0x01, kShift = 0x04, kControl = 0x08;

template <std::size_t N>
std::uint16_t option(Reader& in, const std::array<Option, N>& options) {
    for (const Option& o : options)
        if (in.skip_word(o.word)) return o.bits;
    return 0;
}

void begin(Reader& in, Heading& heading, Say fault) {
    while (!in.skip_begin())
        if (!in.options().is_32 || !read_heading(in, heading)) in.stop_here(fault);
}

// The items up to END, whose BEGIN was read.
void items(Reader& in, Data& out) {
    const bool is_32 = in.options().is_32;
    if (in.at_block_end()) in.stop_here(Say::EmptyMenu);
    while (!in.skip_block_end()) {
        const std::size_t start = out.size();
        const bool is_popup = in.skip_word("POPUP");
        if (!is_popup && !in.skip_word("MENUITEM")) in.stop_here(Say::MenuKind);
        std::uint16_t flags = is_popup ? kPopup : 0, id = 0;
        Text said;
        if (is_popup || !in.skip_word("SEPARATOR")) {
            said = in.text(Say::MenuText);
            in.skip_comma();
            if (!is_popup) id = in.word_number(Say::MenuId);
            for (;;) {
                in.skip_comma();
                const std::uint16_t bits = option(in, kMenuOptions);
                if (bits == 0) break;
                flags |= bits;
            }
        }
        out.u16(is_32 ? flags & 0xFFu : flags);
        if (!is_popup) out.u16(id);
        out.text(said);
        if (is_popup) {
            if (!in.skip_begin()) in.stop_here(Say::BeginInMenu);
            items(in, out);
        }
        if (in.at_block_end()) out.or8(start, kLast);
    }
}

void items_ex(Reader& in, Data& out) {
    constexpr std::uint8_t kPopupEx = 0x01;
    if (in.at_block_end()) in.stop_here(Say::EmptyMenu);
    while (!in.skip_block_end()) {
        const bool is_popup = in.skip_word("POPUP");
        if (!is_popup && !in.skip_word("MENUITEM")) in.stop_here(Say::MenuKind);
        const Text said = in.text(Say::MenuString);
        std::array<std::uint32_t, 4> values{};          // id, type, state and, for a popup, the help's number
        for (std::size_t i = 0; i < (is_popup ? 4u : 3u) && in.skip_comma(); ++i)
            if (in.at_number()) values[i] = in.expression().value;
        out.u32(values[1]);
        out.u32(values[2]);
        out.u32(values[0]);
        const std::size_t flags = out.size();
        out.u16(is_popup ? kPopupEx : 0);
        out.text(said);
        out.align();
        if (is_popup) {
            out.u32(values[3]);
            if (!in.skip_begin()) in.stop_here(Say::MenuBegin);
            items_ex(in, out);
        }
        if (in.at_block_end()) out.or8(flags, kLast);
    }
}

bool is_capital(std::uint32_t c) { return c >= 'A' && c <= 'Z'; }
bool is_small(std::uint32_t c) { return c >= 'a' && c <= 'z'; }

// "^A", "a" or "ab" as a key's number.
std::uint16_t key_of(Reader& in, const Text& t) {
    const bool is_32 = in.options().is_32;
    const std::u16string s = t.characters(in.options().code_page);
    const auto at = [&](std::size_t i) -> std::uint32_t { return is_32 ? s[i] : static_cast<unsigned char>(t.narrow[i]); };
    if (s.empty()) in.stop(Say::InvalidKey);
    if (at(0) == '^') {
        if (s.size() != 2) in.stop(Say::ControlCharacter);
        const std::uint32_t c = is_small(at(1)) ? at(1) - 'a' + 'A' : at(1);
        if (c == '^' && is_32) return '^';
        if (!is_capital(c)) in.stop(Say::ControlCharacterRange);
        return static_cast<std::uint16_t>(c - 'A' + 1);
    }
    if (s.size() > 2) in.stop(Say::InvalidKey);
    return static_cast<std::uint16_t>(s.size() == 2 ? at(0) << 8 | at(1) : at(0));
}

}  // namespace

Bytes menu(Reader& in, Heading& heading) {
    begin(in, heading, Say::BeginInMenu);
    Data out(in.options());
    out.u32(0);                     // (its version and the size of its header: none)
    items(in, out);
    return out.take();
}

Bytes menu_ex(Reader& in, Heading& heading) {
    std::uint32_t help = 0;
    if (in.at_number()) help = in.expression().value;
    begin(in, heading, Say::MenuBegin);
    Data out(in.options());
    out.u16(1);
    out.u16(4);
    out.u32(help);
    items_ex(in, out);
    return out.take();
}

Bytes accelerators(Reader& in, Heading& heading) {
    const bool is_32 = in.options().is_32;
    begin(in, heading, Say::BeginInKeys);
    Data out(in.options());
    if (!is_32 && in.at_block_end()) in.stop_here(Say::KeyExpected);
    std::size_t last = 0;
    while (!in.skip_block_end()) {
        const bool is_text = in.at_text();
        std::uint16_t key = is_text ? key_of(in, in.text()) : in.word_number(Say::KeyExpected);
        if (!in.skip_comma()) in.stop_here(Say::KeyComma);
        const std::uint16_t id = in.word_number(Say::CommandNumber);
        std::uint16_t flags = 0;
        bool is_ascii = false;
        while (in.skip_comma()) {
            if (in.skip_word("ASCII")) {
                is_ascii = true;
                continue;
            }
            const std::uint16_t bits = option(in, kKeyOptions);
            if (bits == 0) in.stop_here(Say::KeyKind);
            flags |= bits;
        }
        const bool is_virtual = (flags & kVirtual) != 0;
        if (!is_text && !is_virtual && !is_ascii && !in.options().is_of_module) in.stop_here(Say::KeyKindMissing);
        if (is_text && is_virtual) {
            if (is_small(key)) key = static_cast<std::uint16_t>(key - 'a' + 'A');
            if (!is_capital(key) && !(key >= '0' && key <= '9')) in.warn(Say::KeyNotVirtual);
        }
        if (!is_virtual && (flags & (kShift | kControl)) != 0 && !in.options().is_of_module) in.warn(Say::KeyWithoutVirtual);
        last = out.size();
        if (is_32) out.u16(flags);
        else out.u8(flags);
        out.u16(key);
        out.u16(id);
        if (is_32) out.u16(0);
    }
    if (out.size() != 0) out.or8(last, kLast);
    return out.take();
}

}  // namespace cb::build::rc
