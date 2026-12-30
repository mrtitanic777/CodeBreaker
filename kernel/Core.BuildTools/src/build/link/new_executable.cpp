#include "build/link/new_executable.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cstdlib>
#include <format>
#include <map>
#include <string_view>
#include <tuple>
#include <utility>

#include "build/link/fault.hpp"
#include "build/link/output.hpp"
#include "build/link/resource_table.hpp"
#include "build/link/table_of_link.hpp"

namespace cb::build::linking {
namespace {

constexpr std::size_t kHeaderSize = 0x40, kSegmentSize = 8, kNewHeader = 0x3C;
constexpr std::uint8_t kMajor = 5, kMinor = 1, kMinorOfLink = 60;       // the linker's version in the header

namespace header_flags {
constexpr std::uint16_t kSingleData = 0x1, kMultipleData = 0x2, kStartsEach = 0x4, kProtectedMode = 0x8, kUsesWindows = 0x300, kLibrary = 0x8000;
}
namespace segment_flags {
constexpr std::uint16_t kData = 0x1, kMoveable = 0x10, kShared = 0x20, kPreload = 0x40, kReadOnly = 0x80, kHasRelocations = 0x100, kPrivilege3 = 0xC00, kDiscardable = 0x1000, k32 = 0x2000;
}
namespace entry_flags {
constexpr std::uint8_t kExported = 1, kSharedData = 2;
constexpr std::uint8_t kMoveable = 0xFF;                    // the kind of a bundle, and the segment of a relocation that goes through an entry
constexpr std::uint16_t kInterrupt = 0x3FCD;                // `int 3Fh` stands in the entry of a moveable segment
}

std::string capitals(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return s;
}

constexpr std::size_t up_to_even(std::size_t v) { return v + (v & 1); }

enum class Source : std::uint8_t { LowByte = 0, Selector = 2, Far16 = 3, Offset16 = 5, Far32 = 11, Offset32 = 13 };
namespace relocation_kind {
constexpr std::uint8_t kInternal = 0, kOrdinal = 1, kName = 2, kFloatingPoint = 3, kAdditive = 4;
}

struct Relocation {
    Source source = Source::Far16;
    std::uint8_t kind = 0;
    std::uint16_t first = 0, second = 0;                    // the segment and the offset or entry; the module and the ordinal or name
    auto operator<=>(const Relocation&) const = default;
};

// The relocations of one segment. Places with the same target are one record: each place has the next one's offset, the last one FFFFh.
class RelocationList {
public:
    void add(std::uint32_t at, const Relocation& r) { sites_.emplace_back(static_cast<std::uint16_t>(at), r); }
    bool empty() const { return sites_.empty(); }

    // Writes the chains into the segment's bytes; the records come back.
    Bytes finish(Bytes& segment) const {
        struct Record {
            std::uint16_t first_at, last_at;
            Relocation what;
        };
        std::vector<Record> records;
        std::map<Relocation, std::size_t> known;
        // (Open Watcom's linker keeps the places in blocks of 64 and begins with the last block. Ours has them in the same order, so that the files compare.)
        constexpr std::size_t kBlock = 64;
        for (std::size_t end = sites_.size(); end != 0;) {
            const std::size_t begin = (end - 1) / kBlock * kBlock;
            for (std::size_t i = begin; i < end; ++i) {
                const auto& [at, r] = sites_[i];
                if ((r.kind & relocation_kind::kAdditive) != 0) {
                    records.push_back({at, at, r});
                    continue;
                }
                const auto [found, is_new] = known.try_emplace(r, records.size());
                if (is_new) {
                    records.push_back({at, at, r});
                } else {
                    put_at(segment, records[found->second].last_at, at, 2);
                    records[found->second].last_at = at;
                }
                put_at(segment, at, 0xFFFF, 2);
            }
            end = begin;
        }
        Bytes out;
        put(out, static_cast<std::uint32_t>(records.size()), 2);
        for (const Record& r : records) {
            put(out, static_cast<std::uint32_t>(r.what.source), 1);
            put(out, r.what.kind, 1);
            put(out, r.first_at, 2);
            put(out, r.what.first, 2);
            put(out, r.what.second, 2);
        }
        return out;
    }

private:
    std::vector<std::pair<std::uint16_t, Relocation>> sites_;
};

// The table of entries: the places that others reach by a number.
class EntryTable {
public:
    struct Entry {
        Location at;
        std::uint8_t flags = 0;
        bool is_number = false;                             // not a place: `at.offset` is a value
    };

    void set(std::uint16_t ordinal, const Entry& e) {
        if (!entries_.emplace(ordinal, e).second) throw Fault(fault::kNotSupported, std::format("two exports have the ordinal {}", ordinal));
        by_place_.try_emplace(std::pair(e.at.loaded, e.at.offset), ordinal);
    }
    std::uint16_t add(const Entry& e) {
        std::uint16_t ordinal = 1;                          // (the first that is free)
        while (entries_.contains(ordinal)) ++ordinal;
        set(ordinal, e);
        return ordinal;
    }
    std::uint16_t of(const Location& at) {
        const auto known = by_place_.find(std::pair(at.loaded, at.offset));
        if (known != by_place_.end()) return known->second;
        const std::uint16_t ordinal = entries_.empty() ? std::uint16_t{1} : static_cast<std::uint16_t>(entries_.rbegin()->first + 1);
        set(ordinal, {.at = at});
        return ordinal;
    }

    template <class IsMoveable>
    Bytes write(IsMoveable is_moveable, std::size_t& moveable) const {
        constexpr std::uint8_t kNumbers = 0xFE;
        Bytes out;
        const auto kind = [&](const Entry& e) { return e.is_number ? kNumbers : is_moveable(e.at.loaded) ? entry_flags::kMoveable : static_cast<std::uint8_t>(e.at.loaded + 1); };
        std::uint16_t next = 1;
        for (auto e = entries_.begin(); e != entries_.end();) {
            for (int gap = e->first - next; gap > 0; gap -= 0xFF) {
                put(out, static_cast<std::uint32_t>(std::min(gap, 0xFF)), 1);
                put(out, 0, 1);
            }
            const std::uint8_t of = kind(e->second);
            const std::size_t count_at = out.size();
            put(out, 0, 1);
            put(out, of, 1);
            next = e->first;
            for (; e != entries_.end() && e->first == next && kind(e->second) == of && out[count_at] < 0xFF; ++e, ++next) {
                ++out[count_at];
                put(out, e->second.flags, 1);
                if (of == entry_flags::kMoveable) {
                    ++moveable;
                    put(out, entry_flags::kInterrupt, 2);
                    put(out, static_cast<std::uint32_t>(e->second.at.loaded + 1), 1);
                }
                put(out, e->second.at.offset, 2);
            }
        }
        put(out, 0, 1);
        return out;
    }

private:
    std::map<std::uint16_t, Entry> entries_;
    std::map<std::pair<std::size_t, std::uint32_t>, std::uint16_t> by_place_;
};

// The names of DLLs and of what is taken from them by name.
class ImportNames {
public:
    // In the order that they are to have.
    ImportNames(const std::vector<const ImportedName*>& all, bool in_capitals) {
        names_.push_back(0);
        for (const ImportedName* const i : all)
            if (!i->entry.empty()) name(i->entry);
        for (const ImportedName* const i : all)
            if (modules_.try_emplace(i->module, static_cast<std::uint16_t>(modules_.size() + 1)).second) put(references_, name(in_capitals ? capitals(i->module) : i->module), 2);
    }
    std::uint16_t module(const std::string& name) const { return modules_.at(name); }
    std::uint16_t entry(const std::string& text) const { return known_.at(text); }
    std::size_t count() const { return modules_.size(); }
    const Bytes& references() const { return references_; }
    const Bytes& names() const { return names_; }

private:
    std::uint16_t name(const std::string& text) {
        const auto [at, is_new] = known_.try_emplace(text, static_cast<std::uint16_t>(names_.size()));
        if (is_new) put_text(names_, text);
        return at->second;
    }

    std::map<std::string, std::uint16_t> modules_, known_;
    Bytes references_, names_;
};

class Writer {
public:
    Writer(const Program& program, ByteView stub, ByteView resources)
        : p_(program), plan_(program.plan()), stub_(stub), is_library_(plan_.format == Format::WindowsLibrary), imports_(all_imports(program), plan_.is_like_link) {
        for (const std::uint32_t unit : {plan_.alignment, plan_.resource_alignment})
            if (unit != 0 && !std::has_single_bit(unit)) throw Fault(fault::kUnknownDirective, "the alignment is not a power of two");
        if (!resources.empty()) resources_ = ResourceTable(resources);
    }

    Bytes run() {
        find_automatic_data();
        if (automatic_) {
            // (the loader makes the heap in the segment as well)
            constexpr std::uint32_t kMost = 0xFFFD;
            const std::uint32_t all = loaded(*automatic_).size - loaded(*automatic_).stack + p_.stack_size() + plan_.heap_size;
            if (all > kMost) throw Fault(fault::kTooMuchData, std::format("default data segment exceeds maximum size by {} bytes", all - kMost));
        }
        fill_segments();
        relocations_.resize(p_.loaded().size());
        make_exports();
        for (std::size_t m = 0; m < p_.modules().size(); ++m)
            for (std::size_t s = 0; s < p_.modules()[m].segments.size(); ++s)
                if (!p_.is_left_out(m, s))
                    for (const Fixup& f : p_.modules()[m].segments[s].fixups) fix(m, s, f);
        if (plan_.alignment != 0) shift_ = std::countr_zero(plan_.alignment);
        for (; shift_ < 16; ++shift_) {                     // (the smallest that reaches the end of the file, when none was asked for)
            const std::uint32_t resource_unit = plan_.resource_alignment == 0 ? 1u << shift_ : plan_.resource_alignment;
            if (auto file = write(resource_unit)) return std::move(*file);
            if (plan_.alignment != 0) break;
        }
        throw Fault(fault::kNotSupported, "the program is too large for its alignment");
    }

private:
    // What is taken from DLLs, in the order it was named.
    static std::vector<const ImportedName*> all_imports(const Program& program) {
        std::vector<const ImportedName*> out;
        for (const ImportedName& i : program.plan().imports) out.push_back(&i);
        for (const ObjectModule& m : program.modules())
            for (const ImportedName& i : m.imports) out.push_back(&i);
        return out;
    }
    const LoadedSegment& loaded(std::size_t i) const { return p_.loaded()[i]; }
    bool is_moveable(std::size_t i) const { return loaded(i).traits.is_moveable.value_or(is_library_); }
    // Whether far pointers to it go through the table of entries, so that the loader may move it. (Not when it begins with an empty segment and nothing
    // was said of it: so x86link has it.)
    bool goes_by_entry(std::size_t i) const { return is_moveable(i) && (loaded(i).traits.is_moveable || p_.segments()[loaded(i).combined.front()].size != 0); }

    Plan::AutomaticData automatic_data() const { return plan_.automatic_data.value_or(is_library_ ? Plan::AutomaticData::One : Plan::AutomaticData::Many); }
    void find_automatic_data() {
        if (automatic_data() != Plan::AutomaticData::None) automatic_ = p_.group("DGROUP");
    }
    void fill_segments() {
        for (const LoadedSegment& l : p_.loaded()) bytes_.emplace_back(l.size, std::uint8_t{0});
        for (const CombinedSegment& c : p_.segments())
            for (const CombinedSegment::Part& part : c.parts) {
                const Bytes& from = p_.modules()[part.module].segments[part.segment].bytes;
                std::ranges::copy(from, bytes_[c.loaded].begin() + c.offset + part.offset);
            }
    }

    // Exports: first those that have a number, then the others behind them.
    struct Export {
        PlannedExport what;
        std::uint16_t ordinal = 0;
    };
    void make_exports() {
        std::vector<PlannedExport> all = plan_.exports;
        const bool is_as_link = plan_.has_upper_case_exports;
        for (const ObjectModule& m : p_.modules())
            for (ExportedName e : m.exports) {
                if (is_as_link) e.name = capitals(std::move(e.name));
                const auto said = std::ranges::find_if(all, [&](const PlannedExport& p) { return p.name == e.name || (p.internal == e.internal && !is_as_link); });
                if (said != all.end()) continue;
                PlannedExport more;
                static_cast<ExportedName&>(more) = e;
                all.push_back(std::move(more));
            }
        if (is_as_link) sort_as_link(all);
        for (const bool with_ordinal : {true, false})
            for (const PlannedExport& e : all) {
                if (e.ordinal.has_value() != with_ordinal) continue;
                const Symbol* const s = p_.symbol(e.internal);
                EntryTable::Entry entry;
                if (s == nullptr || !s->place) throw Fault(fault::kNoExport, std::format("exported symbol {} not found", e.internal));
                if (const auto at = p_.location(*s)) {
                    entry.at = *at;
                } else {
                    entry.at.offset = s->place->offset;
                    entry.is_number = true;
                }
                if (!e.is_entry_only) entry.flags = entry_flags::kExported | (e.has_no_data || automatic_data() != Plan::AutomaticData::One ? 0 : entry_flags::kSharedData);
                std::uint16_t ordinal = e.ordinal.value_or(0);
                if (e.ordinal) entries_.set(ordinal, entry);
                else ordinal = entries_.add(entry);
                if (!e.is_entry_only) exports_.push_back({e, ordinal});
            }
        if (!is_as_link) std::ranges::stable_sort(exports_, {}, &Export::ordinal);
        else std::ranges::stable_sort(exports_, {}, [&](const Export& x) { return std::ranges::find(all, x.what.name, &PlannedExport::name) - all.begin(); });
    }
    // LINK numbers and writes the exports in the order of its table of names. Of two in one place the later one comes first.
    static void sort_as_link(std::vector<PlannedExport>& all) {
        std::ranges::reverse(all);
        std::ranges::stable_sort(all, {}, [](const PlannedExport& e) { return place_in_table_of_link(e.name); });
    }

    static Source source_of(Fixup::Place place) {
        switch (place) {
        case Fixup::Place::LowByte: return Source::LowByte;
        case Fixup::Place::Selector: return Source::Selector;
        case Fixup::Place::Far16: return Source::Far16;
        case Fixup::Place::Offset16: return Source::Offset16;
        case Fixup::Place::Offset32: return Source::Offset32;
        case Fixup::Place::Far32: return Source::Far32;
        case Fixup::Place::HighByte: break;
        }
        throw Fault(fault::kNotSupported, "the loader of Windows cannot put in the high byte of an address");
    }

    // One fixup of a module's segment: written into the bytes, or left to the loader.
    void fix(std::size_t module, std::size_t segment, const Fixup& f) {
        const Location at = p_.location(module, segment, f.offset);
        Location target;
        switch (f.target.kind) {
        case Reference::Kind::Segment: target = p_.location(module, f.target.index, 0); break;
        case Reference::Kind::Group: {
            const auto group = p_.group(p_.modules()[module].groups[f.target.index].name);
            if (!group) return;
            target.loaded = *group;
            break;
        }
        case Reference::Kind::External: {
            const Symbol& s = p_.external(module, f.target.index);
            if (s.import != nullptr) return import(at, f, *s.import);
            if (!s.place) return;                           // (undefined, and that was allowed)
            if (const auto where = p_.location(s)) {
                target = *where;
                break;
            }
            if (const std::uint16_t code = floating_point_code(s.name); code != 0 && f.place == Fixup::Place::Offset16) {
                if (plan_.is_like_link && s.name[1] == 'J') return;            // (LINK marks an instruction once, where it begins)
                relocations_[at.loaded].add(at.offset, {Source::Offset16, relocation_kind::kFloatingPoint | relocation_kind::kAdditive, code, 0});
                return;
            }
            if (plan_.is_like_link && f.place == Fixup::Place::Far16) return;           // (LINK leaves a far pointer to a number at 0)
            return add(at, f.place, s.place->offset + f.displacement);
        }
        }
        target.offset += f.displacement;
        internal(module, at, f, target);
    }

    // The names that mark an instruction of the 8087, which Windows makes a call of its emulator on a machine without one: 0 for other names.
    static std::uint16_t floating_point_code(std::string_view name) {
        if (name.size() != 6 || name[0] != 'F' || (name[1] != 'I' && name[1] != 'J') || !name.ends_with("RQQ")) return 0;
        const std::size_t which = std::string_view("ASCEDW").find(name[2]);     // (a segment prefix SS, CS, ES or none, or an instruction that only waits)
        return which == std::string_view::npos ? std::uint16_t{0} : static_cast<std::uint16_t>(which + 1);
    }
    std::uint32_t written(const Location& at, Fixup::Place place) const {
        const int size = place == Fixup::Place::LowByte || place == Fixup::Place::HighByte ? 1 : place == Fixup::Place::Offset32 || place == Fixup::Place::Far32 ? 4 : 2;
        return number_at(bytes_[at.loaded], at.offset, size);
    }
    // Adds to what stands at the place.
    void add(const Location& at, Fixup::Place place, std::uint32_t value) {
        const int size = place == Fixup::Place::LowByte || place == Fixup::Place::HighByte ? 1 : place == Fixup::Place::Offset32 || place == Fixup::Place::Far32 ? 4 : 2;
        if (place == Fixup::Place::HighByte) value >>= 8;
        put_at(bytes_[at.loaded], at.offset, number_at(bytes_[at.loaded], at.offset, size) + value, size);
    }

    void import(const Location& at, const Fixup& f, const ImportedName& from) {
        if (f.is_relative) throw Fault(fault::kTooFar, std::format("a near reference to {}, which is in {}", from.name, from.module));
        if (f.displacement != 0) add(at, f.place, f.displacement);
        Relocation r{.source = source_of(f.place), .kind = from.entry.empty() ? relocation_kind::kOrdinal : relocation_kind::kName, .first = imports_.module(from.module), .second = from.ordinal};
        if (!from.entry.empty()) r.second = imports_.entry(from.entry);
        if (written(at, f.place) != 0) r.kind |= relocation_kind::kAdditive;
        relocations_[at.loaded].add(at.offset, r);
    }

    void internal(std::size_t module, const Location& at, const Fixup& f, const Location& target) {
        if (f.is_relative) {
            if (target.loaded != at.loaded) throw Fault(fault::kNotNear, std::format("file {}: the target of {:04x}:{:04x} is not in the same segment", p_.modules()[module].called(), at.loaded + 1, at.offset));
            return add(at, f.place, target.offset - at.offset - size_of(f.place));
        }
        switch (f.place) {
        case Fixup::Place::LowByte:
        case Fixup::Place::HighByte:
        case Fixup::Place::Offset32: return add(at, f.place, target.offset);
        case Fixup::Place::Offset16:
            if (!plan_.fixes_offsets_by_entry || !goes_by_entry(target.loaded) || !loaded(target.loaded).is_code) return add(at, f.place, target.offset);
            return relocations_[at.loaded].add(at.offset, {Source::Offset16, relocation_kind::kInternal, entry_flags::kMoveable, entries_.of(target)});
        case Fixup::Place::Selector:
            return relocations_[at.loaded].add(at.offset, {Source::Selector, relocation_kind::kInternal, static_cast<std::uint16_t>(target.loaded + 1), 0});
        case Fixup::Place::Far16:
            if (!plan_.keeps_far_calls && target.loaded == at.loaded && f.offset != 0 && stays_near(at, target)) return;
            return far(at, target);
        case Fixup::Place::Far32:
            add(at, f.place, target.offset);
            return relocations_[at.loaded].add(at.offset + 4, {Source::Selector, relocation_kind::kInternal, static_cast<std::uint16_t>(target.loaded + 1), 0});
        }
    }
    void far(const Location& at, const Location& target) {
        const auto segment = static_cast<std::uint16_t>(target.loaded + 1);
        RelocationList& all = relocations_[at.loaded];
        const bool has_more = written(at, Fixup::Place::Far16) != 0;
        if (has_more && !plan_.is_like_link)
            return all.add(at.offset, {Source::Far16, relocation_kind::kInternal | relocation_kind::kAdditive, segment, static_cast<std::uint16_t>(target.offset)});
        if (plan_.fixes_selectors_only || has_more) {
            add(at, Fixup::Place::Offset16, target.offset);
            return all.add(at.offset + 2, {Source::Selector, relocation_kind::kInternal, segment, 0});
        }
        if (goes_by_entry(target.loaded)) return all.add(at.offset, {Source::Far16, relocation_kind::kInternal, entry_flags::kMoveable, entries_.of(target)});
        all.add(at.offset, {Source::Far16, relocation_kind::kInternal, segment, static_cast<std::uint16_t>(target.offset)});
    }
    // A far call or jump within one segment needs no loader: `push cs / call near`, the place after it even. False: it is neither.
    bool stays_near(const Location& at, Location target) {
        constexpr std::uint8_t kCallFar = 0x9A, kJumpFar = 0xEA, kPushCs = 0x0E, kCallNear = 0xE8, kJumpNear = 0xE9, kNop = 0x90, kDs = 0x3E, kSs = 0x36;
        if (!loaded(at.loaded).is_code) return false;
        Bytes& bytes = bytes_[at.loaded];
        const std::uint8_t what = bytes[at.offset - 1];
        target.offset += written(at, Fixup::Place::Far16);
        const auto write = [&](std::array<std::uint8_t, 3> code, std::size_t opcode_at) {
            // (opcode_at: of the near instruction in the five bytes, its number behind it)
            const std::size_t begin = at.offset - 1;
            for (std::size_t i = 0; i <= opcode_at; ++i) bytes[begin + i] = code[i];
            const std::size_t number = begin + opcode_at + 1;
            put_at(bytes, number, target.offset - static_cast<std::uint32_t>(number) - 2, 2);
            return number + 2;
        };
        constexpr std::int64_t kReach = 0x7FF0;             // (measured: x86link leaves the few last places as they are; LINK makes all near)
        if (!plan_.is_like_link && std::abs(static_cast<std::int64_t>(target.offset) - at.offset) > kReach) return false;
        if (plan_.is_like_link && what == kCallFar) return write({kNop, kPushCs, kCallNear}, 2), true;
        if (what == kCallFar) {
            if ((at.offset & 1) != 0) bytes[write({kPushCs, kCallNear, 0}, 1)] = kNop;
            else write({kPushCs, kDs, kCallNear}, 2);
            // (a nop before the call becomes part of it, as x86link has it)
            if ((at.offset & 1) == 0 && at.offset >= 2 && bytes[at.offset - 2] == kNop) bytes[at.offset - 2] = kSs;
            return true;
        }
        if (what == kJumpFar) {
            const std::size_t rest = write({kJumpNear, 0, 0}, 0);
            constexpr std::uint32_t kMoveAxToAx = 0xC089, kTwoNops = 0x9090;
            put_at(bytes, rest, plan_.is_like_link ? kTwoNops : kMoveAxToAx, 2);
            return true;
        }
        return false;
    }

    std::uint16_t flags_of(std::size_t i) const {
        using namespace segment_flags;
        const LoadedSegment& l = loaded(i);
        const SegmentTraits& t = l.traits;
        std::uint16_t v = plan_.is_real_mode ? 0 : kPrivilege3;
        const auto put_flag = [&](bool on, std::uint16_t flag) {
            if (on) v |= flag;
        };
        put_flag(!l.is_code, kData);
        put_flag(is_moveable(i), kMoveable);
        put_flag(t.is_shared.value_or(is_library_), kShared);
        put_flag(t.is_preloaded.value_or(true), kPreload);
        put_flag(t.is_discardable.value_or(false), kDiscardable);
        put_flag(t.is_read_only.value_or(false), kReadOnly);
        put_flag(l.is_32 || t.is_32.value_or(false), k32);
        put_flag(!relocations_[i].empty(), kHasRelocations);
        return v;
    }

    // Nothing: a place in the file is too far for the alignment.
    std::optional<Bytes> write(std::uint32_t resource_unit) const {
        const std::size_t unit = std::size_t{1} << shift_, count = p_.loaded().size();
        Bytes out(stub_.begin(), stub_.end());
        if (!plan_.stub_as_it_is) fill_up_to(out, 16);
        const std::size_t ne = out.size();
        const auto here = [&] { return static_cast<std::uint32_t>(out.size() - ne); };
        out.resize(ne + kHeaderSize + count * kSegmentSize);
        const std::uint32_t resources_at = here();
        out.resize(out.size() + resources_.size());

        const std::uint32_t resident_at = here();
        const auto put_name = [&](std::string_view name, std::uint16_t ordinal) {
            put_text(out, name);
            put(out, ordinal, 2);
        };
        put_name(plan_.module_name, 0);
        const auto is_resident = [](const Export& e) { return e.what.is_resident || !e.what.ordinal; };
        for (const Export& e : exports_)
            if (is_resident(e)) put_name(e.what.name, e.ordinal);
        put(out, 0, 1);

        const std::uint32_t modules_at = here();
        append(out, imports_.references());
        const std::uint32_t names_at = here();
        append(out, imports_.names());
        const std::uint32_t entries_at = here();
        std::size_t moveable = 0;
        append(out, entries_.write([&](std::size_t i) { return is_moveable(i); }, moveable));
        if (!plan_.is_like_link) put(out, 0, 1);            // (one zero ends the table; x86link writes two)
        const std::uint32_t entries_size = here() - entries_at;

        const std::size_t others_at = out.size();
        put_name(plan_.description, 0);
        for (const Export& e : exports_)
            if (!is_resident(e)) put_name(e.what.name, e.ordinal);
        put(out, 0, 1);
        const std::size_t others_size = out.size() - others_at;

        for (std::size_t i = 0; i < count; ++i) {
            if (loaded(i).stored != 0) fill_up_to(out, unit);
            const LoadedSegment& l = loaded(i);
            const std::size_t record = ne + kHeaderSize + i * kSegmentSize, at = out.size();
            Bytes bytes = bytes_[i];
            const Bytes relocations = relocations_[i].empty() ? Bytes() : relocations_[i].finish(bytes);
            bytes.resize(l.stored);
            std::size_t least = std::max<std::size_t>(l.size - l.stack, bytes.size());
            if (plan_.is_like_link) {                       // (LINK rounds nothing, and leaves zeros at the end to the loader)
                const auto last = std::find_if(bytes.rbegin(), bytes.rend(), [](std::uint8_t b) { return b != 0; });
                bytes.erase(last.base(), bytes.end());
            } else {
                if (bytes.size() % 2 != 0) bytes.push_back(0);
                least = up_to_even(least);
            }
            if (at / unit > 0xFFFF) return std::nullopt;
            put_at(out, record, bytes.empty() ? 0 : static_cast<std::uint32_t>(at / unit), 2);
            put_at(out, record + 2, static_cast<std::uint32_t>(bytes.size()), 2);
            put_at(out, record + 4, flags_of(i), 2);
            put_at(out, record + 6, static_cast<std::uint32_t>(least), 2);
            append(out, bytes);
            append(out, relocations);
        }
        if (resources_.count() != 0) {
            fill_up_to(out, resource_unit);
            const auto table = resources_.table(out.size(), resource_unit);
            if (!table) return std::nullopt;
            std::ranges::copy(*table, out.begin() + static_cast<std::ptrdiff_t>(ne + resources_at));
            append(out, resources_.data(resource_unit));
        }
        header(out, ne, {entries_at, entries_size, static_cast<std::uint32_t>(others_at), static_cast<std::uint32_t>(others_size), resources_at, resident_at, modules_at, names_at, static_cast<std::uint32_t>(moveable)});
        return out;
    }

    struct Tables {
        std::uint32_t entries, entries_size, others, others_size, resources, resident, modules, names, moveable;
    };
    void header(Bytes& out, std::size_t ne, const Tables& t) const {
        Bytes h;
        append(h, as_bytes("NE"));
        put(h, kMajor, 1);
        put(h, plan_.is_like_link ? kMinorOfLink : kMinor, 1);
        put(h, t.entries, 2);
        put(h, t.entries_size, 2);
        put(h, 0, 4);                       // (no check sum)
        using namespace header_flags;
        put(h, static_cast<std::uint32_t>((is_library_ ? kLibrary : 0) | (plan_.has_no_application_type ? 0 : kUsesWindows) | (plan_.is_protected_mode_only ? kProtectedMode : 0) |
                                          (plan_.starts_each_instance ? kStartsEach : 0) | (!automatic_ ? 0 : automatic_data() == Plan::AutomaticData::One ? kSingleData : kMultipleData)), 2);
        put(h, automatic_ ? static_cast<std::uint32_t>(*automatic_ + 1) : 0, 2);
        put(h, plan_.heap_size, 2);
        put(h, p_.stack_size(), 2);
        const auto start = start_address();
        put(h, start ? start->offset : 0, 2);
        put(h, start ? static_cast<std::uint32_t>(start->loaded + 1) : 0, 2);
        put(h, 0, 2);
        put(h, is_library_ || !automatic_ || !p_.has_stack() ? 0 : static_cast<std::uint32_t>(*automatic_ + 1), 2);
        put(h, static_cast<std::uint32_t>(p_.loaded().size()), 2);
        put(h, static_cast<std::uint32_t>(imports_.count()), 2);
        put(h, t.others_size, 2);
        put(h, kHeaderSize, 2);
        put(h, t.resources, 2);
        put(h, t.resident, 2);
        put(h, t.modules, 2);
        put(h, t.names, 2);
        put(h, t.others, 4);
        put(h, t.moveable, 2);
        put(h, static_cast<std::uint32_t>(shift_), 2);
        put(h, static_cast<std::uint32_t>(resources_.count()), 2);
        put(h, 2, 1);                       // (for Windows)
        put(h, static_cast<std::uint32_t>((plan_.runs_in_protected_mode ? 2 : 0) | (plan_.is_font ? 4 : 0)), 1);
        put(h, 0, 6);
        const Version v = plan_.version.value_or(Version{3, 0});
        put(h, static_cast<std::uint32_t>(v.major << 8 | v.minor), 2);
        std::ranges::copy(h, out.begin() + static_cast<std::ptrdiff_t>(ne));
        if (!plan_.stub_as_it_is && !stub_.empty()) put_at(out, kNewHeader, static_cast<std::uint32_t>(ne), 4);
    }
    std::optional<Location> start_address() const {
        if (!plan_.start.empty()) {
            const Symbol* const s = p_.symbol(plan_.start);
            return s == nullptr ? std::nullopt : p_.location(*s);
        }
        for (std::size_t m = 0; m < p_.modules().size(); ++m) {
            const auto& start = p_.modules()[m].start;
            if (!start) continue;
            std::optional<Location> at;
            if (start->target.kind == Reference::Kind::Segment) at = p_.location(m, start->target.index, 0);
            else if (start->target.kind == Reference::Kind::External) at = p_.location(p_.external(m, start->target.index));
            if (at) at->offset += start->displacement;
            return at;
        }
        return std::nullopt;
    }

    const Program& p_;
    const Plan& plan_;
    ByteView stub_;
    bool is_library_;
    int shift_ = 1;
    ResourceTable resources_;
    std::optional<std::size_t> automatic_;
    std::vector<Bytes> bytes_;                              // of the loaded segments
    std::vector<RelocationList> relocations_;
    EntryTable entries_;
    std::vector<Export> exports_;
    ImportNames imports_;
};

}  // namespace

Bytes new_executable(const Program& program, ByteView stub, ByteView resources) { return Writer(program, stub, resources).run(); }

}  // namespace cb::build::linking
