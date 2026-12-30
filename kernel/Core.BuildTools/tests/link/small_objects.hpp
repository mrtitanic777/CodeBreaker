// Small objects and links for the tests of the linker: records of OMF written by hand, linked without files.
#pragma once

#include <cstdint>
#include <format>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "build/link/coff_reader.hpp"
#include "build/link/directives.hpp"
#include "build/link/new_executable.hpp"
#include "build/link/omf_reader.hpp"
#include "build/link/output.hpp"
#include "build/link/program.hpp"

namespace small_objects {

using cb::Bytes;
using cb::ByteView;
namespace linking = cb::build::linking;

inline std::string hex(ByteView b) {
    constexpr std::string_view kDigits = "0123456789abcdef";
    std::string out;
    for (const std::uint8_t v : b) {
        out += kDigits[v >> 4];
        out += kDigits[v & 15];
    }
    return out;
}

// Writes an object. Segments, names and groups have the numbers in which they were given, from 1 on.
class Object {
public:
    static constexpr std::uint8_t kByte = 0x28, kWord = 0x48, kParagraph = 0x68, kStack = 0x74;     // a segment's alignment, all but the stack public

    explicit Object(std::string_view name) {
        Bytes text;
        linking::put_text(text, name);
        record(0x80, text);
        name_of("");
    }
    int segment(std::string_view name, std::string_view class_name, std::uint32_t size, std::uint8_t alignment = kWord) {
        Bytes r{alignment};
        linking::put(r, size, 2);
        r.push_back(name_of(name));
        r.push_back(name_of(class_name));
        r.push_back(1);
        record(0x98, r);
        return ++segments_;
    }
    int code(std::string_view name, Bytes bytes) {
        const int s = segment(name, "CODE", static_cast<std::uint32_t>(bytes.size()));
        data(s, bytes);
        return s;
    }
    void group(std::string_view name, std::initializer_list<int> segments) {
        Bytes r{name_of(name)};
        for (const int s : segments) {
            r.push_back(0xFF);
            r.push_back(static_cast<std::uint8_t>(s));
        }
        record(0x9A, r);
    }
    int external(std::string_view name, std::uint8_t kind = 0x8C) {
        Bytes r;
        linking::put_text(r, name);
        r.push_back(0);
        record(kind, r);
        return ++externals_;
    }
    int common(std::string_view name, std::uint8_t size) {
        Bytes r;
        linking::put_text(r, name);
        r.insert(r.end(), {0, 0x62, size});
        record(0xB0, r);
        return ++externals_;
    }
    void defines(std::string_view name, int segment, std::uint32_t offset) {
        Bytes r{0, static_cast<std::uint8_t>(segment)};
        if (segment == 0) linking::put(r, 0, 2);
        linking::put_text(r, name);
        linking::put(r, offset, 2);
        r.push_back(0);
        record(0x90, r);
    }
    // No place in the program: `offset` from a paragraph of memory.
    void defines_in_memory(std::string_view name, std::uint16_t paragraph, std::uint16_t offset) {
        Bytes r{0, 0};
        linking::put(r, paragraph, 2);
        linking::put_text(r, name);
        linking::put(r, offset, 2);
        r.push_back(0);
        record(0x90, r);
    }
    // The lines from here on are of another source file.
    void source(std::string_view name) {
        Bytes r;
        linking::put_text(r, name);
        record(0x80, r);
    }
    struct Line {
        std::uint16_t number = 0, offset = 0;
    };
    void lines(int segment, std::initializer_list<Line> all) {
        Bytes r{0, static_cast<std::uint8_t>(segment)};
        for (const Line& l : all) {
            linking::put(r, l.number, 2);
            linking::put(r, l.offset, 2);
        }
        record(0x94, r);
    }
    void data(int segment, ByteView bytes) {
        Bytes r{static_cast<std::uint8_t>(segment), 0, 0};
        r.insert(r.end(), bytes.begin(), bytes.end());
        record(0xA0, r);
    }
    // In the last data. `place`: 1 an offset, 2 a selector, 3 both.
    void refers(std::uint32_t at, int place, int external, bool is_relative = false) {
        record(0x9C, {static_cast<std::uint8_t>((is_relative ? 0x80 : 0xC0) | place << 2 | static_cast<int>(at >> 8)), static_cast<std::uint8_t>(at), 0x56, static_cast<std::uint8_t>(external)});
    }
    // A function that stands apart. `attributes`: which of several is kept in the high half, 0x10 any; in the low half the room, 1 for far code.
    void apart(std::string_view name, std::uint8_t attributes, int in_segment, ByteView bytes, std::uint8_t how = 0) {
        const std::uint8_t called = name_of(name);
        Bytes r{how, attributes, 0, 0, 0, 0};
        if ((attributes & 15) == 0) r.insert(r.end(), {0, static_cast<std::uint8_t>(in_segment)});
        r.push_back(called);
        r.insert(r.end(), bytes.begin(), bytes.end());
        record(0xC2, r);
    }
    // A number is added to the first byte of the last function that stands apart.
    void adds(std::uint8_t name, std::uint8_t value) { record(0xC8, {0, name, 0, 0, value, 0}); }
    // A static name of the module's own; its number.
    std::uint8_t static_name(std::string_view name) {
        Bytes r;
        linking::put_text(r, name);
        record(0xCA, r);
        names_.push_back(std::string("static ") + std::string(name));
        return static_cast<std::uint8_t>(names_.size());
    }
    void apart(std::uint8_t name, ByteView bytes) {
        Bytes r{4, 0x11, 0, 0, 0, 0, name};
        r.insert(r.end(), bytes.begin(), bytes.end());
        record(0xC2, r);
    }
    void comment(std::uint8_t kind, std::string_view text) {
        Bytes r{0, kind};
        cb::append(r, cb::as_bytes(text));
        record(0x88, r);
    }
    void record(std::uint8_t kind, const Bytes& bytes) {
        out_.push_back(kind);
        linking::put(out_, static_cast<std::uint32_t>(bytes.size() + 1), 2);
        out_.insert(out_.end(), bytes.begin(), bytes.end());
        out_.push_back(0);                  // (no sum)
    }
    Bytes done(std::optional<int> start_in = std::nullopt) {
        if (start_in) record(0x8A, {0xC0, 0x50, static_cast<std::uint8_t>(*start_in), 0, 0});
        else record(0x8A, {0});
        return out_;
    }

private:
    std::uint8_t name_of(std::string_view name) {
        for (std::size_t i = 0; i < names_.size(); ++i)
            if (names_[i] == name) return static_cast<std::uint8_t>(i + 1);
        Bytes r;
        linking::put_text(r, name);
        record(0x96, r);
        names_.emplace_back(name);
        return static_cast<std::uint8_t>(names_.size());
    }

    Bytes out_;
    std::vector<std::string> names_;
    int segments_ = 0, externals_ = 0;
};

// A library: its header, the objects each at a multiple of 16, its end. `needs`: for each object the numbers of others, for an extended dictionary.
inline Bytes library(const std::vector<Bytes>& objects, const std::vector<std::vector<int>>& needs = {}) {
    constexpr std::size_t kPage = 16;
    Bytes out{0xF0, kPage - 3, 0};
    linking::fill_up_to(out, kPage);
    std::vector<std::size_t> pages;
    for (const Bytes& o : objects) {
        pages.push_back(out.size() / kPage);
        cb::append(out, o);
        linking::fill_up_to(out, kPage);
    }
    out.insert(out.end(), {0xF1, kPage - 3, 0});
    linking::fill_up_to(out, kPage);
    if (needs.empty()) return out;
    linking::put_at(out, 3, static_cast<std::uint32_t>(out.size()), 4);         // (a dictionary of no blocks)
    Bytes lists, table;
    for (std::size_t i = 0; i < needs.size(); ++i) {
        linking::put(table, static_cast<std::uint32_t>(pages[i]), 2);
        linking::put(table, static_cast<std::uint32_t>(4 * needs.size() + lists.size()), 2);
        linking::put(lists, static_cast<std::uint32_t>(needs[i].size()), 2);
        for (const int n : needs[i]) linking::put(lists, static_cast<std::uint32_t>(n), 2);
    }
    out.push_back(0xF2);
    linking::put(out, static_cast<std::uint32_t>(table.size() + lists.size()), 2);
    linking::put(out, static_cast<std::uint32_t>(needs.size()), 2);
    cb::append(out, table);
    cb::append(out, lists);
    return out;
}

struct Linked {
    std::string said;                       // `1027 text;`
    std::optional<linking::Program> program;

    // `ssss:oooo` of a name.
    std::string at(const std::string& name) const {
        const linking::Symbol* const s = program->symbol(name);
        const auto where = s == nullptr ? std::nullopt : program->location(*s);
        return where ? std::format("{:04x}:{:04x}", where->loaded + 1, where->offset) : "none";
    }
    // The segments as the loader has them: `A+B|C`.
    std::string segments() const {
        std::string out;
        for (const linking::LoadedSegment& l : program->loaded()) {
            if (!out.empty()) out += '|';
            for (const std::size_t c : l.combined) out += (c == l.combined.front() ? "" : "+") + program->segments()[c].name;
        }
        return out;
    }
};

inline Linked linked(const std::string& directives, const std::vector<Bytes>& objects, const std::vector<Bytes>& libraries = {}) {
    Linked out;
    linking::Plan plan = linking::read_directives(directives, [](const std::string&) { return std::optional<Bytes>(); });
    std::vector<linking::ObjectModule> modules;
    for (std::size_t i = 0; i < objects.size(); ++i) modules.push_back((linking::is_coff(objects[i]) ? linking::read_coff : linking::read_omf)(objects[i], std::format("{}.obj", i + 1)));
    for (std::size_t i = 0; i < libraries.size(); ++i) plan.libraries.push_back(std::format("{}.lib", i + 1));
    linking::Libraries all(
        [&](const std::string& name) {
            const std::size_t n = static_cast<std::size_t>(name.front() - '1');
            return n < libraries.size() ? std::optional(libraries[n]) : std::nullopt;
        },
        {}, plan.is_case_exact);
    out.program.emplace(std::move(plan), std::move(modules), all, [&](int number, const std::string& text) { out.said += std::format("{} {};", number, text); });
    return out;
}

}  // namespace small_objects
