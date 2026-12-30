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
    static constexpr std::uint32_t kCode = 0x60000020, kData = 0xC0000040, kZeros = 0xC0000080, kApart = 0x1000, kForLinker = 0xA00;
    static constexpr std::uint8_t kExternal = 2, kStatic = 3;
    static constexpr std::uint16_t kAddress = 6, kFromSection = 0xB, kRelative = 0x14;

    // Its number, from 1 on. `alignment`: a power of two, up to 64.
    int section(std::string_view name, std::uint32_t flags, Bytes bytes, std::uint32_t alignment = 1) {
        std::uint32_t code = 1;
        while (1u << (code - 1) < alignment) ++code;
        sections_.push_back({std::string(name), flags | code << 20, std::move(bytes), {}});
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
        for (const Section& s : sections_) {
            const auto size = static_cast<std::uint32_t>(s.bytes.size()), relocations = static_cast<std::uint32_t>(s.relocations.size());
            const bool has_bytes = (s.flags & 0x80) == 0;
            Bytes name = cb::to_bytes(s.name);
            name.resize(8);
            cb::append(heads, name);
            linking::put(heads, 0, 4);
            linking::put(heads, 0, 4);
            linking::put(heads, size, 4);
            linking::put(heads, has_bytes ? at : 0, 4);
            linking::put(heads, relocations == 0 ? 0 : at + (has_bytes ? size : 0), 4);
            linking::put(heads, 0, 4);
            linking::put(heads, relocations / kRelocation, 2);
            linking::put(heads, 0, 2);
            linking::put(heads, s.flags, 4);
            if (has_bytes) cb::append(contents, s.bytes);
            cb::append(contents, s.relocations);
            at += (has_bytes ? size : 0) + relocations;
        }
        Bytes out;
        linking::put(out, 0x14C, 2);
        linking::put(out, static_cast<std::uint32_t>(sections_.size()), 2);
        linking::put(out, 0, 4);
        linking::put(out, at, 4);
        linking::put(out, symbol_count_, 4);
        linking::put(out, 0, 4);
        cb::append(out, heads);
        cb::append(out, contents);
        cb::append(out, symbols_);
        linking::put(out, static_cast<std::uint32_t>(4 + texts_.size()), 4);
        cb::append(out, texts_);
        return out;
    }

private:
    static constexpr std::size_t kSymbolSize = 18;
    struct Section {
        std::string name;
        std::uint32_t flags = 0;
        Bytes bytes, relocations;
    };
    std::vector<Section> sections_;
    std::uint32_t symbol_count_ = 0;
    Bytes symbols_, texts_;
};

}  // namespace small_objects
