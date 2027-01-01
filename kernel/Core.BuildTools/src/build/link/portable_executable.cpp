#include "build/link/portable_executable.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "build/link/debugger_records.hpp"
#include "build/link/export_table.hpp"
#include "build/link/fault.hpp"
#include "build/link/output.hpp"
#include "build/link/resource_tree.hpp"

namespace cb::build::linking {
namespace {

constexpr std::uint32_t kPage = 0x1000;
constexpr std::uint16_t kNative = 1;                // the subsystem of drivers

namespace program_flags {
constexpr std::uint32_t kIsFixed = 0x1, kExecutable = 0x2, kHasNoLines = 0x4, kHasNoLocals = 0x8, kIsLittle = 0x80, kIs32 = 0x100, kLibrary = 0x2000;
}
// The parts of a program that the loader finds by their number.
enum class Part : std::uint8_t { Exports, Imports, Resources, Exceptions, Security, Relocations, ForDebuggers, ThreadData = 9 };
constexpr std::size_t kParts = 16;

constexpr std::uint8_t kStop = 0xCC;                // LINK fills the gaps in code with it

constexpr std::uint32_t kPlaceOfHead = 8;           // the header of the program stands at a multiple of it

// All that stands before the first section, in the file.
std::uint32_t headers_size(const Program& program, std::size_t stub_size, std::size_t sections) {
    const Plan& plan = program.plan();
    constexpr std::uint32_t kHeads = 0x18 + 0xE0, kSectionHead = 40, kUnit = 0x200;
    // (LINK 2.50 leaves the room of the sections that nobody refers to)
    std::size_t size = up_to(static_cast<std::uint32_t>(stub_size), kPlaceOfHead) + kHeads + kSectionHead * (sections + (plan.is_like_link_32 ? program.sections_left_out() : 0));
    for (const std::string& c : plan.comments) size += c.size() + 1;
    return up_to(static_cast<std::uint32_t>(size), plan.alignment == 0 ? kUnit : plan.alignment);
}

struct Section {
    std::string name;
    std::uint32_t address = 0, size = 0;            // as loaded; the size may be left out, then that in the file counts
    std::uint32_t flags = 0;
    Bytes bytes;
};

class Writer {
public:
    Writer(const Program& program, ByteView stub, ByteView resources, std::uint32_t time, const std::vector<std::string>& libraries)
        : p_(program), plan_(program.plan()), stub_(stub), resources_(resources), libraries_(libraries), time_(time), is_library_(plan_.format == Format::NtLibrary), is_like_link_(plan_.is_like_link_32) {}

    Bytes run() {
        for (const LoadedSegment& l : p_.loaded()) add(l);
        for (const CombinedSegment& c : p_.segments())
            for (const CombinedSegment::Part& part : c.parts)
                std::ranges::copy(p_.modules()[part.module].segments[part.segment].bytes, sections_[c.loaded].bytes.begin() + c.offset + part.offset);
        for (std::size_t m = 0; m < p_.modules().size(); ++m)
            for (std::size_t s = 0; s < p_.modules()[m].segments.size(); ++s)
                if (!p_.is_left_out(m, s))
                    for (const Fixup& f : p_.modules()[m].segments[s].fixups) fix(m, s, f);
        for (std::size_t i = 0; i < p_.loaded().size(); ++i) sections_[i].bytes.resize(p_.loaded()[i].stored);
        if (const auto tables = p_.group(".idata")) parts_[index(Part::Imports)] = {sections_[*tables].address, sections_[*tables].size};
        if (const auto m = p_.debug_directory()) parts_[index(Part::ForDebuggers)] = {address(p_.location(*m, 0, 0)), kDebugEntrySize * (frame_records(p_).empty() ? 2u : 3u)};
        thread_data();
        exports();
        if (is_like_link_) resources();
        relocations();
        if (!plan_.description.empty()) {
            Bytes text = to_bytes(plan_.description);
            text.push_back(0);
            add(std::nullopt, ".desc", 0, std::move(text));
        }
        if (!is_like_link_) resources();
        std::erase_if(sections_, [](const Section& s) { return s.size == 0 && s.bytes.empty(); });
        return file();
    }

private:
    static constexpr std::size_t index(Part p) { return static_cast<std::size_t>(p); }
    std::uint32_t next_address() const {
        if (sections_.empty()) return p_.first_address();
        const Section& last = sections_.back();
        return up_to(last.address + std::max(last.size, static_cast<std::uint32_t>(last.bytes.size())), plan_.section_alignment);
    }
    void add(const LoadedSegment& l) {
        using namespace section_flags;
        if (is_like_link_) {
            sections_.push_back({.name = l.name, .address = l.address, .size = l.size, .flags = l.section_flags, .bytes = Bytes(l.size, l.is_code ? kStop : 0)});
            return;
        }
        const CombinedSegment& first = p_.segments()[l.combined.front()];
        const bool can_write = !l.is_code && !l.traits.is_read_only.value_or(false);
        sections_.push_back({.name = first.group.empty() ? "AUTO" : first.group,
                             .address = l.address,
                             .size = l.size,
                             .flags = kReadable | (l.is_code ? kCode | kExecutable : kData) | (can_write ? kWritable : 0) | (l.traits.is_shared.value_or(false) ? kShared : 0) | (l.traits.is_pageable.value_or(true) ? 0 : kStays),
                             .bytes = Bytes(l.size)});
    }
    void add(std::optional<Part> part, std::string name, std::uint32_t flags, Bytes bytes) {
        using namespace section_flags;
        const std::uint32_t at = next_address();
        // (wlink gives the resources with what fills up their section)
        const auto size = static_cast<std::uint32_t>(bytes.size());
        if (part) parts_[index(*part)] = {at, part == Part::Resources && !is_like_link_ ? up_to(size, unit()) : size};
        sections_.push_back({.name = std::move(name), .address = at, .size = is_like_link_ ? size : 0, .flags = kData | kReadable | flags, .bytes = std::move(bytes)});
    }

    // The table of the variables that each thread has for itself: the C library gives it under this name.
    void thread_data() {
        constexpr std::uint32_t kSize = 24;
        const Symbol* const table = p_.symbol("__tls_used");
        if (table == nullptr) return;
        if (const auto at = p_.location(*table)) parts_[index(Part::ThreadData)] = {address(*at), kSize};
    }

    void resources() {
        if (!resources_.empty()) add(Part::Resources, ".rsrc", 0, resource_tree(resources_, next_address(), time_, is_like_link_));
    }

    std::uint32_t address(const Location& at) const { return p_.loaded()[at.loaded].address + at.offset; }

    void fix(std::size_t module, std::size_t segment, const Fixup& f) {
        const Location at = p_.location(module, segment, f.offset);
        std::optional<Location> target;
        bool stands_at_base = false;
        std::uint32_t number = f.displacement;                              // what is added when the target is a number of its own
        switch (f.target.kind) {
        case Reference::Kind::Segment: target = p_.location(module, f.target.index, 0); break;
        case Reference::Kind::Group:
            if (const auto group = p_.group(p_.modules()[module].groups[f.target.index].name)) target = Location{*group, 0};
            break;
        case Reference::Kind::External: {
            const Symbol& s = p_.external(module, f.target.index);
            if (!s.place) {                                                 // (undefined, and that was allowed)
                if (!is_like_link_) return;
                stands_at_base = true;                                      // (LINK 2.50 takes the place where the program begins)
                break;
            }
            target = p_.location(s);
            if (!target) number += s.place->offset;
            break;
        }
        }
        const std::uint32_t place = address(at), to = target ? address(*target) + number : number;
        const bool has_place = target || stands_at_base;
        const int size = static_cast<int>(size_of(f.place));
        const auto add = [&](std::uint32_t v) { put_at(sections_[at.loaded].bytes, at.offset, number_at(sections_[at.loaded].bytes, at.offset, size) + v, size); };
        if (f.is_relative) return add(has_place ? to - place - size_of(f.place) : to - base() - place - size_of(f.place));
        switch (f.place) {
        case Fixup::Place::FromBase32: return add(to);
        case Fixup::Place::FromSection32: return add(target ? target->offset + number : number);
        case Fixup::Place::Offset32:
            if (has_place) relocated_.push_back(place);
            return add(has_place ? to + base() : to);
        case Fixup::Place::LowByte:
        case Fixup::Place::Offset16: return add(target ? to + base() : to);
        default: throw Fault(fault::kNotSupported, std::format("module {}: a kind of address that a program for Windows NT does not have", p_.modules()[module].called()));
        }
    }

    // Of what stands in the file.
    std::uint32_t unit() const { return plan_.alignment == 0 ? 0x200 : plan_.alignment; }
    std::uint32_t base() const { return plan_.base_address(); }

    void exports() {
        const std::vector<ExportEntry> entries = exports_of(p_);
        if (entries.empty()) return;
        const std::uint32_t at = next_address();
        add(Part::Exports, ".edata", 0, export_table(entries, plan_.module_name, at, is_like_link_ ? std::optional(time_) : std::nullopt));
    }

    // Blocks of 4 KB, each with the places in it that hold an address; in a block they stand in the order in which they were written. A program with no such
    // place has one block without places, as LINK 2.23 to 3.00 write it for a DLL and for an EXE (with /FIXED no section, and the mark that it cannot be moved):
    // without the section Windows 95 does not load a DLL that it has to move (IMM32).
    void relocations() {
        if (!plan_.has_relocations) return;
        if (is_like_link_) std::ranges::sort(relocated_);
        constexpr std::uint32_t kWhole32 = 0x3000;
        constexpr std::size_t kLot = 256;
        std::ranges::stable_sort(relocated_, {}, [](std::uint32_t at) { return at / kPage; });
        Bytes out;
        for (std::size_t i = 0; i < relocated_.size();) {
            const std::uint32_t page = relocated_[i] / kPage;
            const std::size_t begin = out.size();
            put(out, page * kPage, 4);
            put(out, 0, 4);
            std::size_t end = i;
            while (end < relocated_.size() && relocated_[end] / kPage == page) ++end;
            // (wlink has them in lots of 256, the last lot first)
            for (std::size_t to = end; to > i;) {
                const std::size_t from = is_like_link_ ? i : i + (to - i - 1) / kLot * kLot;
                for (std::size_t k = from; k < to; ++k) put(out, kWhole32 | relocated_[k] % kPage, 2);
                to = from;
            }
            i = end;
            fill_up_to(out, 4);
            put_at(out, begin + 4, static_cast<std::uint32_t>(out.size() - begin), 4);
        }
        if (out.empty()) {
            put(out, 0, 4);
            put(out, 8, 4);
        }
        const std::uint32_t room = is_like_link_ ? room_for_relocations() : 0;
        add(Part::Relocations, ".reloc", section_flags::kDiscardable, std::move(out));
        if (is_like_link_) sections_.back().size = room;
    }
    // LINK 2.50 makes its room before it knows which pages have relocations and what is left out: two bytes for each, and ten for each page.
    std::uint32_t room_for_relocations() const {
        std::uint32_t count = 0, pages = 0;
        for (const ObjectModule& m : p_.modules())
            for (const ObjectSegment& s : m.segments) {
                if (p_.is_double(static_cast<std::size_t>(&m - p_.modules().data()), static_cast<std::size_t>(&s - m.segments.data()))) continue;
                count += static_cast<std::uint32_t>(std::ranges::count_if(s.fixups, [](const Fixup& f) { return f.place == Fixup::Place::Offset32 && !f.is_relative; }));
            }
        for (const Section& s : sections_) pages += up_to(s.size, plan_.section_alignment) / kPage;
        count = std::max(count, 1u);
        return 2 * count + 10 * std::min(count, pages);
    }

    // Behind the sections, and only the directory in one of them says where: the program's name, the frames and the CodeView information.
    void for_debuggers(Bytes& out, const std::vector<std::size_t>& places) const {
        enum class Type : std::uint8_t { CodeView = 2, Frames = 3, Name = 4 };
        const auto [address, size] = parts_[index(Part::ForDebuggers)];
        const auto section = std::ranges::find_if(sections_, [&](const Section& s) { return s.address <= address && address < s.address + s.size; });
        std::size_t entry = places[static_cast<std::size_t>(section - sections_.begin())] + address - section->address;
        const auto add = [&](Type type, const Bytes& bytes) {
            constexpr std::size_t kTime = 4, kType = 12;
            put_at(out, entry + kTime, time_, 4);
            put_at(out, entry + kType, static_cast<std::uint32_t>(type), 4);
            put_at(out, entry + kType + 4, static_cast<std::uint32_t>(bytes.size()), 4);
            put_at(out, entry + kType + 12, static_cast<std::uint32_t>(out.size()), 4);
            append(out, bytes);
            entry += kDebugEntrySize;
        };
        constexpr std::size_t kNameRoom = 260;
        Bytes name;
        put(name, 1, 4);
        put(name, 12 + kNameRoom, 4);
        put(name, 0, 4);
        append(name, as_bytes(std::string_view(plan_.output).substr(0, kNameRoom - 1)));
        name.resize(12 + kNameRoom);
        add(Type::Name, name);
        if (size > 2 * kDebugEntrySize) add(Type::Frames, frame_records(p_));
        SectionsForDebugger sections;
        for (const LoadedSegment& l : p_.loaded()) sections.numbers.push_back(static_cast<std::uint16_t>(std::ranges::find(sections_, l.address, &Section::address) - sections_.begin() + 1));
        if (const auto exported = parts_[index(Part::Exports)].first; exported != 0) sections.exports = static_cast<std::uint16_t>(std::ranges::find(sections_, exported, &Section::address) - sections_.begin() + 1);
        for (const Section& s : sections_) sections.all.push_back({s.flags, up_to(std::max(s.size, static_cast<std::uint32_t>(s.bytes.size())), unit())});
        add(Type::CodeView, code_view(p_, sections, libraries_));
    }

    Bytes file() const {
        const std::uint32_t unit = this->unit();
        Bytes out(stub_.begin(), stub_.end());
        fill_up_to(out, kPlaceOfHead);
        const std::size_t pe = out.size();
        if (pe >= 0x40) put_at(out, 0x3C, static_cast<std::uint32_t>(pe), 4);
        const std::uint32_t heads_size = headers_size(p_, stub_.size(), sections_.size());
        std::uint32_t code_size = 0, data_size = 0, no_data_size = 0;
        Bytes heads, contents;
        std::vector<std::size_t> places;                                // of the sections, in the file
        for (const Section& s : sections_) {
            const std::uint32_t given = is_like_link_ && s.name == ".reloc" ? s.size : static_cast<std::uint32_t>(s.bytes.size());
            const auto stored = up_to(given, unit);
            const bool is_code = (s.flags & section_flags::kCode) != 0;
            if (is_code) code_size += stored;
            else if ((s.flags & section_flags::kNoData) != 0) no_data_size += up_to(s.size, unit);
            else if (s.size != 0) data_size += stored;
            Bytes name = to_bytes(std::string_view(s.name).substr(0, 8));
            name.resize(8);
            append(heads, name);
            put(heads, s.size, 4);
            put(heads, s.address, 4);
            put(heads, stored, 4);
            put(heads, stored == 0 ? 0 : heads_size + static_cast<std::uint32_t>(contents.size()), 4);
            put(heads, 0, 4);
            put(heads, 0, 4);
            put(heads, 0, 4);
            put(heads, s.flags, 4);
            places.push_back(heads_size + contents.size());
            append(contents, s.bytes);
            contents.resize(contents.size() - s.bytes.size() + stored);
        }
        head(out, code_size, data_size, no_data_size, heads_size);
        append(out, heads);
        for (const std::string& c : plan_.comments) {
            append(out, as_bytes(c));
            out.push_back(0);
        }
        out.resize(heads_size);
        append(out, contents);
        if (p_.debug_directory()) for_debuggers(out, places);
        return out;
    }
    void head(Bytes& out, std::uint32_t code_size, std::uint32_t data_size, std::uint32_t no_data_size, std::uint32_t heads_size) const {
        using namespace program_flags;
        constexpr std::uint32_t kI386 = 0x14C, kOptionalSize = 0xE0, kMagic = 0x10B;
        append(out, Bytes{'P', 'E', 0, 0});
        put(out, kI386, 2);
        put(out, static_cast<std::uint32_t>(sections_.size()), 2);
        put(out, time_, 4);
        put(out, 0, 4);                                 // (no symbols)
        put(out, 0, 4);
        put(out, kOptionalSize, 2);
        put(out, kExecutable | (!is_like_link_ ? kIsLittle : plan_.has_code_view ? 0 : kHasNoLines | kHasNoLocals) | kIs32 | (plan_.has_relocations ? 0 : kIsFixed) | (is_library_ ? kLibrary : 0), 2);

        const auto first = [&](bool is_code, std::uint32_t if_none) {
            const auto s = std::ranges::find_if(p_.loaded(), [&](const LoadedSegment& l) { return l.is_code == is_code; });
            return s == p_.loaded().end() ? if_none : s->address;
        };
        // (LINK 2.50: where code would begin, and what comes behind the code)
        const std::uint32_t code_at = first(true, is_like_link_ ? plan_.section_alignment : 0);
        std::uint32_t code_end = code_at;
        for (const Section& s : sections_)
            if ((s.flags & section_flags::kCode) != 0) code_end = std::max(code_end, up_to(s.address + s.size, plan_.section_alignment));
        const Version linker = plan_.linker_version.value_or(Version{2, 18}), system = plan_.system_version.value_or(Version{1, 11}), own = plan_.version.value_or(Version{});
        put(out, kMagic, 2);
        put(out, linker.major, 1);
        put(out, linker.minor, 1);
        put(out, code_size, 4);
        put(out, data_size, 4);
        put(out, no_data_size, 4);
        const auto start = p_.start();
        put(out, start ? address(*start) : 0, 4);
        put(out, code_at, 4);
        put(out, first(false, is_like_link_ ? code_end : 0), 4);
        put(out, base(), 4);
        put(out, plan_.section_alignment, 4);
        put(out, unit(), 4);
        for (const Version& v : {system, own, plan_.subsystem_version.value_or(is_like_link_ && plan_.subsystem == kNative ? Version{1, 0} : Version{3, 10})}) {
            put(out, v.major, 2);
            put(out, v.minor, 2);
        }
        put(out, 0, 4);
        put(out, next_address(), 4);
        put(out, heads_size, 4);
        put(out, 0, 4);                                 // (no check sum)
        put(out, plan_.subsystem, 2);
        put(out, plan_.starts_each_instance * 3u | plan_.ends_each_instance * 2u | plan_.starts_each_thread * 4u | plan_.ends_each_thread * 8u, 2);
        const std::uint32_t stack = p_.stack_size(), heap = plan_.heap_size.value_or(0x2000);
        put(out, stack, 4);
        put(out, std::min(stack, plan_.stack_commit.value_or(0x10000)), 4);
        put(out, heap, 4);
        put(out, std::min(heap, plan_.heap_commit.value_or(0x1000)), 4);
        put(out, 0, 4);
        put(out, static_cast<std::uint32_t>(kParts), 4);
        for (const auto& [at, size] : parts_) {
            put(out, at, 4);
            put(out, size, 4);
        }
    }
    const Program& p_;
    const Plan& plan_;
    ByteView stub_, resources_;
    const std::vector<std::string>& libraries_;
    std::uint32_t time_;
    bool is_library_, is_like_link_;
    std::vector<Section> sections_;                     // first the loaded segments, in their order
    std::array<std::pair<std::uint32_t, std::uint32_t>, kParts> parts_{};
    std::vector<std::uint32_t> relocated_;
};

}  // namespace

std::uint32_t first_address(const Program& program, std::size_t stub_size) {
    const Plan& plan = program.plan();
    const auto parts = std::ranges::count_if(program.loaded(), [](const LoadedSegment& l) { return l.size != 0; });
    const std::size_t sections = static_cast<std::size_t>(parts) + !exports_of(program).empty() + !plan.resources.empty() + plan.has_relocations + !plan.description.empty();
    return up_to(headers_size(program, stub_size, sections), plan.section_alignment);
}

Bytes portable_executable(const Program& program, ByteView stub, ByteView resources, std::uint32_t time, const std::vector<std::string>& libraries) { return Writer(program, stub, resources, time, libraries).run(); }

}  // namespace cb::build::linking
