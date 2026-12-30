#include "build/rc/bind.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <map>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <variant>

#include "build/rc/resource_file.hpp"

namespace cb::build::rc {
namespace {

// Where the numbers stand in an NE header.
namespace header {
inline constexpr std::size_t kSize = 0x40, kEntries = 0x04, kEntriesSize = 0x06, kFlags = 0x0C, kEntryPoint = 0x16, kSegmentCount = 0x1C, kNamesSize = 0x20, kSegments = 0x22,
                             kResources = 0x24, kResidentNames = 0x26, kModules = 0x28, kImports = 0x2A, kNames = 0x2C, kShift = 0x32, kOtherFlags = 0x37, kFastStart = 0x38,
                             kFastSize = 0x3A, kVersion = 0x3E;
}
namespace segment {
inline constexpr std::uint16_t kData = 0x1, kPreload = 0x40, kHasRelocations = 0x100, kDiscardable = 0x1000;
}
constexpr std::size_t kNewHeader = 0x3C;                // in the header for DOS
constexpr std::uint32_t kDos = 0x5A4D, kWindows = 0x454E;      // what the headers begin with
constexpr std::uint8_t kHasFastArea = 0x8;              // of the other flags
constexpr std::uint16_t kUsesWindows = 0x300;           // of the flags: it calls the functions of Windows
constexpr std::uint16_t kResourceFlags = 0xC00;         // RC puts them on every resource
constexpr std::size_t kEntrySize = 12, kKindSize = 8;   // in the table of resources

// The kinds that Microsoft's RC puts first, in its order; the others follow as they come.
constexpr std::array<std::uint16_t, 11> kFirstKinds = {12, 14, 2, 4, 5, 6, 7, 8, 9, 10, 16};

struct Fault : std::runtime_error {
    using std::runtime_error::runtime_error;
};

constexpr std::size_t k64 = 0x10000;

constexpr std::size_t up_to(std::size_t v, std::size_t unit) { return (v + unit - 1) / unit * unit; }

struct Segment {
    std::size_t at = 0, size = 0, relocations = 0, least = 0;   // `at` 0: it has no bytes in the file
    std::uint16_t flags = 0;
    std::size_t record = 0;                                     // where its record stands
};

struct Resource {
    Entry entry;
    std::size_t at = 0;
};
struct KindOf {
    Name kind;
    std::vector<Resource> all;
};

class Binder {
public:
    Binder(ByteView program, ByteView res, const Binding& how) : in_(program), res_(res), how_(how) {}
    Bound run();

private:
    std::uint32_t u8(std::size_t at) const {
        if (at >= in_.size()) throw Fault("RC : fatal error RW1021: I/O error reading file.");
        return in_[at];
    }
    std::uint32_t u16(std::size_t at) const { return u8(at) | u8(at + 1) << 8; }
    std::uint32_t u32(std::size_t at) const { return u16(at) | u16(at + 2) << 16; }
    void set16(std::size_t at, std::size_t v) {
        out_.at(at) = static_cast<std::uint8_t>(v);
        out_.at(at + 1) = static_cast<std::uint8_t>(v >> 8);
    }
    // A place or a size in units of the program's alignment.
    std::size_t units(std::size_t bytes) const {
        const std::size_t n = up_to(bytes, unit_) / unit_;
        if (n > 0xFFFF) throw Fault(std::format("RC : fatal error : the program is too large for its alignment of {} bytes", unit_));
        return n;
    }
    void say(std::string text) { bound_.said.push_back({std::move(text), false}); }
    void warn(std::string text) { bound_.said.push_back({std::move(text), true}); }

    void read_segments();
    void sort_resources();
    Bytes table_of_resources() const;
    void put_header(const Bytes& table);
    void put_segments(bool is_fast);
    void put_segment(std::size_t number, Segment& s, bool is_fast);
    void put_resources(bool is_fast, bool is_preload);
    // The next place in the area for fast loading: behind the end there is always room, which Windows takes for the block's header.
    std::size_t next_fast() const {
        constexpr std::size_t kParagraph = 16, kLeast = 32;
        const std::size_t unit = std::max(unit_, kLeast);
        return up_to(out_.size(), kParagraph) / unit * unit + unit;
    }

    ByteView in_, res_;
    Binding how_;
    Bound bound_;
    Bytes out_;
    std::size_t ne_ = 0, unit_ = 0, shift_ = 0;
    std::vector<Segment> segments_;
    std::vector<KindOf> kinds_;
    std::size_t table_at_ = 0;          // of the resources
};

void Binder::read_segments() {
    const std::size_t count = u16(ne_ + header::kSegmentCount), table = ne_ + u16(ne_ + header::kSegments);
    constexpr std::size_t kRecord = 8, kRelocation = 8;
    for (std::size_t i = 0; i < count; ++i) {
        Segment s;
        s.record = table + i * kRecord;
        s.at = std::size_t{u16(s.record)} << shift_;
        s.size = u16(s.record + 2);
        s.flags = static_cast<std::uint16_t>(u16(s.record + 4));
        s.least = u16(s.record + 6);
        if (s.at != 0 && s.size == 0) s.size = k64;
        if (s.least == 0) s.least = k64;
        if (s.at != 0 && (s.flags & segment::kHasRelocations) != 0) s.relocations = 2 + std::size_t{u16(s.at + s.size)} * kRelocation;
        if (s.at + s.size + s.relocations > in_.size()) throw Fault("RC : fatal error RW1021: I/O error reading file.");
        segments_.push_back(s);
    }
}

void Binder::sort_resources() {
    auto entries = entries_of(res_, false);
    if (!entries) throw Fault("RC : fatal error : the .RES file is damaged, or is one of 32 bits");
    // (a table of names, of Windows 3.0, is left out)
    std::erase_if(*entries, [](const Entry& e) { return e.heading.kind == Name(static_cast<std::uint16_t>(Kind::NameTable)); });
    const auto of_kind = [&](const Name& kind) { return std::ranges::find(kinds_, kind, &KindOf::kind); };
    for (const std::uint16_t first : kFirstKinds)
        if (std::ranges::any_of(*entries, [&](const Entry& e) { return e.heading.kind == Name(first); })) kinds_.push_back({first, {}});
    for (const Entry& e : *entries) {
        if (of_kind(e.heading.kind) == kinds_.end()) kinds_.push_back({e.heading.kind, {}});
        of_kind(e.heading.kind)->all.push_back({e, 0});
    }
}

// The table with its names; the places are still to come.
Bytes Binder::table_of_resources() const {
    if (kinds_.empty()) return {};
    std::size_t names_at = 2 + 2;
    for (const KindOf& k : kinds_) names_at += kKindSize + k.all.size() * kEntrySize;
    Bytes out, names;
    const auto put16 = [&](std::size_t v) {
        out.push_back(static_cast<std::uint8_t>(v));
        out.push_back(static_cast<std::uint8_t>(v >> 8));
    };
    const auto put_name = [&](const Name& name) {
        constexpr std::uint16_t kIsNumber = 0x8000;
        if (const auto* number = std::get_if<std::uint16_t>(&name)) return put16(*number | kIsNumber);
        const std::string text = std::get<std::string>(name).substr(0, 0xFF);
        put16(names_at + names.size());
        names.push_back(static_cast<std::uint8_t>(text.size()));
        append(names, as_bytes(text));
    };
    put16(shift_);
    for (const KindOf& k : kinds_) {
        put_name(k.kind);
        put16(k.all.size());
        put16(0), put16(0);
        for (const Resource& r : k.all) {
            put16(0);
            put16(units(r.entry.data.size()));
            put16(r.entry.heading.memory | kResourceFlags);
            put_name(r.entry.heading.name);
            put16(0), put16(0);
        }
    }
    put16(0);
    append(out, names);
    return out;
}

// Everything before the first segment.
void Binder::put_header(const Bytes& table) {
    const std::size_t old_at = u16(ne_ + header::kResources), behind = u16(ne_ + header::kResidentNames);
    const std::size_t names = u32(ne_ + header::kNames), names_size = u16(ne_ + header::kNamesSize);
    const std::size_t end = std::max(names + names_size, ne_ + u16(ne_ + header::kEntries) + u16(ne_ + header::kEntriesSize));
    if (old_at < header::kSize || behind < old_at || end < ne_ + behind || end > in_.size() || names < ne_ + behind) throw Fault("RC : fatal error : the tables of the program are in an order that is not known here");
    table_at_ = ne_ + old_at;
    out_.assign(in_.begin(), in_.begin() + static_cast<std::ptrdiff_t>(table_at_));
    append(out_, table);
    append(out_, in_.subspan(ne_ + behind, end - ne_ - behind));
    const auto moved = [&](std::size_t offset) {
        const std::size_t to = offset + table.size() - (behind - old_at);
        if (to > 0xFFFF) throw Fault("RC : fatal error : the program has too many resources");
        return to;
    };
    for (const std::size_t field : {header::kEntries, header::kResidentNames, header::kModules, header::kImports}) set16(ne_ + field, moved(u16(ne_ + field)));
    const std::size_t new_names = names + table.size() - (behind - old_at);
    set16(ne_ + header::kNames, new_names);
    set16(ne_ + header::kNames + 2, new_names >> 16);
    // (marks that no switch asks for go away)
    set16(ne_ + header::kFlags, (u16(ne_ + header::kFlags) & ~std::uint32_t{mark::kAll}) | how_.marks | kUsesWindows);
    set16(ne_ + header::kVersion, how_.version);
}

void Binder::put_segment(std::size_t number, Segment& s, bool is_fast) {
    if (s.at == 0) return;
    if (is_fast && s.relocations != 0 && std::max(s.size, s.least) + s.relocations - 2 > k64)
        throw Fault(std::format("RC : fatal error RW1031: Segment {} and its\n\t  relocation information is too large for load\n\t  optimization. Make the segment LOADONCALL or\n\t  "
                                "rerun RC using the -K switch if the segment must\n\t  be preloaded.", number));
    say(std::format("Copying segment {} ({} bytes)", number, s.size));
    out_.resize(is_fast ? next_fast() : up_to(out_.size(), unit_));
    const std::size_t to = out_.size();
    append(out_, in_.subspan(s.at, s.size));
    if (is_fast && s.least > s.size) out_.resize(to + s.least);
    set16(s.record, units(to));
    set16(s.record + 2, out_.size() - to);
    append(out_, in_.subspan(s.at + s.size, s.relocations));
}

void Binder::put_segments(bool is_fast) {
    const std::size_t entry = u16(ne_ + header::kEntryPoint);
    for (std::size_t i = 0; i < segments_.size(); ++i) {
        Segment& s = segments_[i];
        const bool was_preload = (s.flags & segment::kPreload) != 0;
        if (is_fast == !how_.keeps_order && !was_preload) {
            const std::string_view why = (s.flags & segment::kDiscardable) == 0 ? "Non-discardable" : (s.flags & segment::kData) != 0 ? "Data" : i + 1 == entry ? "Entry point" : "";
            if (!why.empty()) {
                warn(std::format("RC: warning RW4002: {} segment {} set to PRELOAD", why, i + 1));
                s.flags |= segment::kPreload;
                set16(s.record + 4, s.flags);
            }
        }
        if (how_.keeps_order || is_fast == ((s.flags & segment::kPreload) != 0)) put_segment(i + 1, s, is_fast);
    }
}

void Binder::put_resources(bool is_fast, bool is_preload) {
    const auto shown = [](const Name& n) { return std::holds_alternative<std::uint16_t>(n) ? std::to_string(std::get<std::uint16_t>(n)) : std::get<std::string>(n); };
    std::size_t record = table_at_ + 2;
    for (KindOf& k : kinds_) {
        record += kKindSize;
        for (Resource& r : k.all) {
            if (how_.keeps_order || is_preload == ((r.entry.heading.memory & memory::kPreload) != 0)) {
                say(std::format("Writing resource {}.{} ({} bytes)", shown(r.entry.heading.name), shown(k.kind), r.entry.data.size()));
                out_.resize(up_to(out_.size(), unit_));
                set16(record, units(out_.size()));
                append(out_, r.entry.data);
                out_.resize(is_fast ? next_fast() : up_to(out_.size(), unit_));
            }
            record += kEntrySize;
        }
    }
}

Bound Binder::run() {
    try {
        ne_ = u32(kNewHeader);
        constexpr std::size_t kUsualShift = 9, kLargestShift = 15;
        bound_.is_no_program = u16(0) != kDos || ne_ + header::kSize > in_.size() || u16(ne_) != kWindows || u16(ne_ + header::kShift) > kLargestShift;
        if (bound_.is_no_program) throw Fault("File not created by LINK");
        shift_ = u16(ne_ + header::kShift) == 0 ? kUsualShift : u16(ne_ + header::kShift);
        unit_ = std::size_t{1} << shift_;
        read_segments();
        sort_resources();
        put_header(table_of_resources());
        if (how_.keeps_order) {
            put_segments(false);
            if (!kinds_.empty()) say(std::format("Resources will be aligned on {} byte boundaries", unit_));
            put_resources(false, false);
        } else {
            say("Sorting preload segments and resources into fast-load section");
            out_.resize(next_fast());
            const std::size_t start = out_.size();
            put_segments(true);
            out_.resize(next_fast());
            if (!kinds_.empty()) {
                put_resources(true, true);
                out_.resize(next_fast());
            }
            const std::size_t size = out_.size() - start;
            put_segments(false);
            put_resources(false, false);
            out_.at(ne_ + header::kOtherFlags) |= kHasFastArea;
            set16(ne_ + header::kFastStart, units(start));
            set16(ne_ + header::kFastSize, units(size));
            say(std::format("Fastload area is {} bytes at offset 0x{:X}.", size, start));
        }
        bound_.program = std::move(out_);
    } catch (const Fault& f) {
        bound_.fault = f.what();
    }
    return std::move(bound_);
}

}  // namespace

Bound put_in(ByteView program, ByteView res, const Binding& how) { return Binder(program, res, how).run(); }

}  // namespace cb::build::rc
