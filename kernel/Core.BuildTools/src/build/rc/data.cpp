#include "build/rc/data.hpp"

namespace cb::build::rc {

void Data::text(const Text& t) {
    if (is_32_) {
        const std::u16string all = t.characters(code_page_);
        for (const char16_t c : std::u16string_view(all).substr(0, all.find(u'\0'))) u16(c);
        u16(0);
    } else {
        bytes(as_bytes(std::string_view(t.narrow).substr(0, t.narrow.find('\0'))));
        u8(0);
    }
}

void Data::name(const Name& n) {
    if (const auto* id = std::get_if<std::uint16_t>(&n)) {
        if (is_32_) u16(0xFFFF);
        else u8(0xFF);
        u16(*id);
    } else {
        text(std::get<std::string>(n));
    }
}

void Data::raw(const Text& t) {
    if (t.is_wide) {
        for (const char16_t c : t.wide) u16(c);
    } else {
        bytes(as_bytes(t.narrow));
    }
}

void put_values(Reader& in, Data& out, Say fault) {
    while (!in.skip_block_end()) {
        if (in.skip_comma()) continue;
        if (in.at_text()) out.raw(in.text());
        else if (in.at_mark(')')) in.stop(Say::MismatchedParentheses);
        else out.value(in.expression(fault));
    }
}

}  // namespace cb::build::rc
