// COFF objects and archives for the tests of the linker, written by hand.
#pragma once

#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "small_objects.hpp"

namespace small_objects {

class CoffObject {
public:
    static constexpr std::uint32_t kCode = 0x60000020, kData = 0xC0000040, kZeros = 0xC0000080, kApart = 0x1000, kForLinker = 0xA00, kForDebuggers = 0x42000040;
    static constexpr std::uint8_t kExternal = 2, kStatic = 3;
    static constexpr std::uint16_t kAddress = 6, kSectionNumber = 0xA, kFromSection = 0xB, kRelative = 0x14;

    // Its number, from 1 on. `alignment`: a power of two, up to 64.
    int section(std::string_view name, std::uint32_t flags, Bytes bytes, std::uint32_t alignment = 1) {
        std::uint32_t code = 1;
        while (1u << (code - 1) < alignment) ++code;
        sections_.push_back({std::string(name), flags | code << 20, std::move(bytes), {}, {}});
        return static_cast<int>(sections_.size());
    }
    // One that stands apart: the record that says which of several is kept (2: any), then the name it is known by.
    int apart(std::string_view name, std::uint8_t choice, Bytes bytes, std::string_view section_name = ".text") {
        const auto size = static_cast<std::uint32_t>(bytes.size());
        const int s = section(section_name, kCode | kApart, std::move(bytes));
        symbol(section_name, s, 0, kStatic, 1);
        Bytes more;
        linking::put(more, size, 4);
        more.resize(14);
        more.push_back(choice);
        more.resize(kSymbolSize);
        cb::append(symbols_, more);
        ++symbol_count_;
        symbol(name, s, 0);
        return s;
    }
    // The section is there only when `other` is.
    void goes_with(std::string_view name, int section, int other) {
        constexpr std::size_t kWith = 12;
        symbol(name, section, 0, kStatic, 1);
        more(0, 0);
        linking::put_at(symbols_, symbols_.size() - kSymbolSize + kWith, static_cast<std::uint32_t>(other), 2);
        linking::put_at(symbols_, symbols_.size() - kSymbolSize + kWith + 2, 5, 1);
    }
    // Its number, for relocations. Section 0 and a value: a variable of that size that any module may define.
    std::uint32_t symbol(std::string_view name, int section, std::uint32_t value, std::uint8_t storage = kExternal, std::uint8_t more = 0) {
        constexpr std::size_t kShort = 8;
        if (name.size() <= kShort) {
            Bytes text = cb::to_bytes(name);
            text.resize(kShort);
            cb::append(symbols_, text);
        } else {
            linking::put(symbols_, 0, 4);
            linking::put(symbols_, static_cast<std::uint32_t>(4 + texts_.size()), 4);
            cb::append(texts_, cb::as_bytes(name));
            texts_.push_back(0);
        }
        linking::put(symbols_, value, 4);
        linking::put(symbols_, static_cast<std::uint32_t>(section), 2);
        linking::put(symbols_, 0, 2);
        symbols_.insert(symbols_.end(), {storage, more});
        return symbol_count_++;
    }
    // `name` is another name for `other`, in all modules.
    void second_name(std::string_view name, std::string_view other) {
        constexpr std::uint8_t kWeak = 105;
        constexpr std::uint32_t kAlias = 3;
        const std::uint32_t target = symbol(other, 0, 0);
        symbol(name, 0, 0, kWeak, 1);
        more(target, kAlias);
    }
    // The source file that what follows comes from.
    void file(std::string_view name) {
        symbol(".file", kDebugging, 0, 103, 1);
        Bytes more = cb::to_bytes(name);
        more.resize(kSymbolSize);
        cb::append(symbols_, more);
        ++symbol_count_;
    }
    struct Line {
        std::uint32_t place = 0;
        std::uint16_t number = 0;
    };
    // A function whose first line is `first`; `lines`: places in the section, and the numbers counted from there on. All come from the file named last.
    void function(std::string_view name, int section, std::uint32_t at, std::uint32_t size, std::uint16_t first, const std::vector<Line>& lines) {
        constexpr std::uint8_t kFunction = 101;
        constexpr std::size_t kType = 14;
        Bytes& all = sections_[static_cast<std::size_t>(section) - 1].lines;
        const std::uint32_t number = symbol(name, section, at, kExternal, 1);
        linking::put_at(symbols_, symbols_.size() - kSymbolSize + kType, 0x20, 2);
        line_places_.push_back({symbols_.size() + 8, section, static_cast<std::uint32_t>(all.size())});
        more(0, size);
        linking::put(all, number, 4);
        linking::put(all, 0, 2);
        for (const auto& [place, line] : lines) {
            linking::put(all, place, 4);
            linking::put(all, line, 2);
        }
        symbol(".bf", section, at, kFunction, 1);
        more(0, first);
        symbol(".lf", section, static_cast<std::uint32_t>(lines.size()) + 1, kFunction);
        symbol(".ef", section, at + size, kFunction, 1);
        more(0, 0);
    }
    void refers(int section, std::uint32_t at, std::uint32_t symbol, std::uint16_t kind) {
        Bytes& r = sections_[static_cast<std::size_t>(section) - 1].relocations;
        linking::put(r, at, 4);
        linking::put(r, symbol, 4);
        linking::put(r, kind, 2);
    }
    Bytes done() const {
        constexpr std::uint32_t kHeader = 20, kSection = 40, kRelocation = 10;
        std::uint32_t at = kHeader + kSection * static_cast<std::uint32_t>(sections_.size());
        Bytes heads, contents;
        std::vector<std::uint32_t> lines_at;
        Bytes symbols = symbols_;
        for (const Section& s : sections_) {
            const auto size = static_cast<std::uint32_t>(s.bytes.size()), relocations = static_cast<std::uint32_t>(s.relocations.size()), lines = static_cast<std::uint32_t>(s.lines.size());
            constexpr std::uint32_t kLine = 6;
            const bool has_bytes = (s.flags & 0x80) == 0;
            Bytes name = cb::to_bytes(s.name);
            name.resize(8);
            cb::append(heads, name);
            linking::put(heads, 0, 4);
            linking::put(heads, 0, 4);
            linking::put(heads, size, 4);
            linking::put(heads, has_bytes ? at : 0, 4);
            linking::put(heads, relocations == 0 ? 0 : at + (has_bytes ? size : 0), 4);
            lines_at.push_back(at + (has_bytes ? size : 0) + relocations);
            linking::put(heads, lines == 0 ? 0 : lines_at.back(), 4);
            linking::put(heads, relocations / kRelocation, 2);
            linking::put(heads, lines / kLine, 2);
            linking::put(heads, s.flags, 4);
            if (has_bytes) cb::append(contents, s.bytes);
            cb::append(contents, s.relocations);
            cb::append(contents, s.lines);
            at += (has_bytes ? size : 0) + relocations + lines;
        }
        for (const LinePlace& l : line_places_) linking::put_at(symbols, l.at, lines_at[static_cast<std::size_t>(l.section) - 1] + l.offset, 4);
        Bytes out;
        linking::put(out, 0x14C, 2);
        linking::put(out, static_cast<std::uint32_t>(sections_.size()), 2);
        linking::put(out, 0, 4);
        linking::put(out, at, 4);
        linking::put(out, symbol_count_, 4);
        linking::put(out, 0, 4);
        cb::append(out, heads);
        cb::append(out, contents);
        cb::append(out, symbols);
        linking::put(out, static_cast<std::uint32_t>(4 + texts_.size()), 4);
        cb::append(out, texts_);
        return out;
    }

private:
    static constexpr std::size_t kSymbolSize = 18;
    static constexpr int kDebugging = -2;
    // The record behind a symbol, with a number at the beginning and one behind it.
    void more(std::uint32_t first, std::uint32_t second) {
        linking::put(symbols_, first, 4);
        linking::put(symbols_, second, 4);
        symbols_.resize(symbols_.size() + kSymbolSize - 8);
        ++symbol_count_;
    }
    struct LinePlace {
        std::size_t at = 0;                 // in the symbols
        int section = 0;
        std::uint32_t offset = 0;           // in its lines
    };
    struct Section {
        std::string name;
        std::uint32_t flags = 0;
        Bytes bytes, relocations, lines;
    };
    std::vector<Section> sections_;
    std::vector<LinePlace> line_places_;
    std::uint32_t symbol_count_ = 0;
    Bytes symbols_, texts_;
};

struct ArchiveMember {
    std::string defines;                    // what the archive's index says of it
    Bytes object;
};
inline Bytes archive(const std::vector<ArchiveMember>& members) {
    const auto head = [](std::string_view name, std::size_t size) { return cb::to_bytes(std::format("{:<16}{:<12}{:<6}{:<6}{:<8}{:<10}`\n", name, 0, "", "", 0, size)); };
    const auto put_big = [](Bytes& out, std::size_t v) {
        for (const int shift : {24, 16, 8, 0}) out.push_back(static_cast<std::uint8_t>(v >> shift));
    };
    Bytes names, bodies;
    for (const ArchiveMember& m : members) {
        cb::append(names, cb::as_bytes(m.defines));
        names.push_back(0);
    }
    const std::size_t index = 4 + 4 * members.size() + names.size();
    const std::size_t first = 8 + 60 + index + index % 2;
    Bytes out = cb::to_bytes("!<arch>\n");
    cb::append(out, head("/", index));
    put_big(out, members.size());
    for (const ArchiveMember& m : members) {
        put_big(out, first + bodies.size());
        cb::append(bodies, head("m.obj/", m.object.size()));
        cb::append(bodies, m.object);
        if (m.object.size() % 2 != 0) bodies.push_back('\n');
    }
    cb::append(out, names);
    if (index % 2 != 0) out.push_back('\n');
    cb::append(out, bodies);
    return out;
}

}  // namespace small_objects
