#include "build/front/object_writer.hpp"

#include <array>
#include <cstddef>
#include <utility>

namespace cb::build::front {
namespace {

// Of a program with nothing in it, by LINK 2.50: 32 bits, version 2.50, sections at 1000h and 200h, system 1.0, a megabyte of stack and of heap.
std::vector<std::uint8_t> program_header() {
    constexpr std::size_t kSize = 0xE0;
    std::vector<std::uint8_t> out(kSize);
    const auto put = [&](std::size_t at, std::uint32_t v) {
        for (std::size_t i = 0; i < 4; ++i) out[at + i] = static_cast<std::uint8_t>(v >> (8 * i));
    };
    constexpr std::uint32_t kMagicAndVersion = 0x3202010B;
    put(0, kMagicAndVersion);
    for (const auto& [at, value] : std::array<std::pair<std::size_t, std::uint32_t>, 8>{
             {{0x20, 0x1000}, {0x24, 0x200}, {0x28, 1}, {0x48, 0x100000}, {0x4C, 0x1000}, {0x50, 0x100000}, {0x54, 0x1000}, {0x5C, 0x10}}})
        put(at, value);
    return out;
}

}  // namespace

void put_number(std::vector<std::uint8_t>& to, std::uint32_t value, int size) {
    for (int i = 0; i < size; ++i) to.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
}
void put_text(std::vector<std::uint8_t>& to, std::string_view text) { to.insert(to.end(), text.begin(), text.end()); }

int ObjectWriter::section(std::string name, Bytes bytes, std::uint32_t kind) {
    parts_.push_back({std::move(name), std::move(bytes), kind, {}});
    return static_cast<int>(parts_.size());
}
int ObjectWriter::symbol(std::string name, int section, Storage storage, std::uint32_t value) {
    names_.push_back({std::move(name), section, storage, value, -1, places_});
    return places_++;
}
int ObjectWriter::repeatable(int section, int with) {
    names_.push_back({part(section).name, section, Static, 0, with, places_});
    return std::exchange(places_, places_ + 2);
}
void ObjectWriter::relocate(int section, std::uint32_t at, int symbol, Relocation kind) { part(section).fixes.push_back({at, symbol, kind}); }

ObjectWriter::Bytes ObjectWriter::bytes() const {
    constexpr std::uint32_t kHeader = 20, kSection = 40, kFix = 10;
    constexpr std::uint32_t kOnlyOnce = 1, kWithAnother = 5;        // (what the linker does with a second one)
    constexpr std::uint32_t kI386 = 0x14C, kFor32Bits = 0x100;
    const Bytes optional = has_program_header_ ? program_header() : Bytes();
    const auto size_of = [](const auto& list) { return static_cast<std::uint32_t>(list.size()); };
    std::uint32_t at = kHeader + size_of(optional) + kSection * size_of(parts_);
    std::uint32_t symbols = at;
    for (const Part& p : parts_) symbols += size_of(p.bytes) + kFix * size_of(p.fixes);

    Bytes out, long_names;
    const auto put_name = [&](const std::string& name) {
        constexpr std::size_t kShort = 8;
        if (name.size() <= kShort) {
            std::string field = name;
            field.resize(kShort);
            put_text(out, field);
            return;
        }
        put_number(out, 0, 4);
        put_number(out, 4 + size_of(long_names), 4);
        put_text(long_names, name);
        long_names.push_back(0);
    };
    put_number(out, kI386, 2);
    put_number(out, size_of(parts_), 2);
    put_number(out, 0, 4);                  // (no date: the same input makes the same file)
    put_number(out, symbols, 4);
    put_number(out, static_cast<std::uint32_t>(places_), 4);
    put_number(out, size_of(optional), 2);
    put_number(out, kFor32Bits, 2);
    out.insert(out.end(), optional.begin(), optional.end());
    for (const Part& p : parts_) {
        std::string field = p.name;
        field.resize(8);
        put_text(out, field);
        put_number(out, 0, 4);
        put_number(out, 0, 4);
        put_number(out, size_of(p.bytes), 4);
        put_number(out, at, 4);
        at += size_of(p.bytes);
        put_number(out, p.fixes.empty() ? 0 : at, 4);
        put_number(out, 0, 4);
        put_number(out, size_of(p.fixes), 2);
        put_number(out, 0, 2);
        put_number(out, p.kind, 4);
        at += kFix * size_of(p.fixes);
    }
    for (const Part& p : parts_) {
        out.insert(out.end(), p.bytes.begin(), p.bytes.end());
        for (const Fix& f : p.fixes) {
            put_number(out, f.at, 4);
            put_number(out, static_cast<std::uint32_t>(f.symbol), 4);
            put_number(out, f.kind, 2);
        }
    }
    for (const Name& n : names_) {
        put_name(n.text);
        put_number(out, n.value, 4);
        put_number(out, static_cast<std::uint32_t>(n.section), 2);
        put_number(out, 0, 2);
        put_number(out, n.storage, 1);
        put_number(out, n.with < 0 ? 0 : 1, 1);
        if (n.with < 0) continue;
        const Part& p = parts_[static_cast<std::size_t>(n.section) - 1];
        put_number(out, size_of(p.bytes), 4);
        put_number(out, size_of(p.fixes), 2);
        put_number(out, 0, 2);
        put_number(out, 0, 4);
        put_number(out, static_cast<std::uint32_t>(n.with), 2);
        put_number(out, n.with == 0 ? kOnlyOnce : kWithAnother, 1);
        put_number(out, 0, 3);
    }
    put_number(out, 4 + size_of(long_names), 4);
    out.insert(out.end(), long_names.begin(), long_names.end());
    return out;
}

}  // namespace cb::build::front
