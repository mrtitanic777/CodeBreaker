#include "build/link/dos_program.hpp"

#include <algorithm>
#include <format>
#include <string>
#include <utility>
#include <vector>

#include "build/link/fault.hpp"
#include "build/link/fixed_names.hpp"
#include "build/link/near_calls.hpp"
#include "build/link/output.hpp"

namespace cb::build::linking {
namespace {

constexpr std::uint32_t kParagraph = 16;
constexpr int kNoSegments = 1019, kStackIgnored = 1087;                 // warnings

class Writer {
public:
    Writer(const Program& program, const Program::Say& say)
        : p_(program), plan_(program.plan()), say_(say), is_com_(plan_.format == Format::DosCom), is_raw_(plan_.format == Format::RawBinary), near_calls_(plan_.is_like_link) {}

    Bytes run() {
        fill();
        for (std::size_t m = 0; m < p_.modules().size(); ++m) fix(m);
        std::uint32_t stored = 0;
        for (const LoadedSegment& l : p_.loaded())
            if (l.stored != 0) stored = std::max(stored, place(l.address) + l.stored);
        image_.resize(stored);
        return is_raw_ ? std::move(image_) : is_com_ ? com() : exe();
    }

private:
    // In the image, that begins where the program does.
    std::uint32_t place(std::uint32_t linear) const { return linear - p_.first_address(); }

    void fill() {
        for (const LoadedSegment& l : p_.loaded()) memory_ = std::max(memory_, place(l.address) + l.size);
        image_.resize(memory_);
        for (const CombinedSegment& c : p_.segments())
            for (const CombinedSegment::Part& part : c.parts)
                std::ranges::copy(p_.modules()[part.module].segments[part.segment].bytes, image_.begin() + place(p_.linear({c.loaded, c.offset + part.offset})));
    }

    // The fixups of a module in the order of its object, whatever segments they are in: so the table of relocations has them.
    void fix(std::size_t m) {
        const ObjectModule& module = p_.modules()[m];
        std::vector<std::pair<std::size_t, const Fixup*>> all;
        for (std::size_t s = 0; s < module.segments.size(); ++s)
            if (!p_.is_left_out(m, s))
                for (const Fixup& f : module.segments[s].fixups) all.emplace_back(s, &f);
        std::ranges::stable_sort(all, {}, [](const auto& x) { return x.second->number; });
        for (const auto& [s, f] : all) fix(m, s, *f);
    }

    struct Target {
        std::uint32_t linear = 0;
        std::uint16_t frame = 0;
        bool is_number = false;                         // no place in the program
        bool is_missing = false;                        // undefined, and that was allowed
    };
    Target target(std::size_t module, const Reference& r) const {
        switch (r.kind) {
        case Reference::Kind::Segment: return {.linear = p_.linear(p_.location(module, r.index, 0)), .frame = p_.paragraph(module, r.index)};
        case Reference::Kind::Group: {
            const auto group = p_.group(p_.modules()[module].groups[r.index].name);
            if (!group) return {.is_missing = true};
            return {.linear = p_.linear({*group, 0}), .frame = p_.paragraph(*group)};
        }
        case Reference::Kind::External: break;
        }
        const Symbol& s = p_.external(module, r.index);
        if (!s.place) return {.is_missing = true};
        const auto at = p_.location(s);
        if (!at) return {.linear = s.place->offset, .frame = s.place->paragraph, .is_number = true};
        return {.linear = p_.linear(*at), .frame = p_.paragraph(at->loaded)};
    }

    void fix(std::size_t module, std::size_t segment, const Fixup& f) {
        const Location where = p_.location(module, segment, f.offset);
        const std::uint32_t linear = p_.linear(where), at = place(linear);
        Target to = target(module, f.target);
        if (to.is_missing) return;
        if (f.frame && !to.is_number)
            if (const Target frame = target(module, *f.frame); !frame.is_missing && !frame.is_number) to.frame = frame.frame;
        // (a .com file has one frame, whatever segment an object names; but the place of a segment itself is counted from its own paragraph)
        const auto data = p_.group("DGROUP");
        const bool is_of_itself = !f.frame && f.target.kind == Reference::Kind::Segment;
        if (is_com_ && plan_.is_like_link && data && !to.is_number && !is_of_itself) to.frame = p_.paragraph(*data);

        const std::uint32_t value = to.linear + f.displacement;
        if (f.is_relative && !(to.is_number && plan_.is_like_link)) return add(at, f.place, to.is_number ? value - offset_of(where) - size_of(f.place) : value - linear - size_of(f.place));
        const std::uint32_t offset = value - to.frame * kParagraph;
        const bool has_selector = f.place == Fixup::Place::Selector || f.place == Fixup::Place::Far16 || f.place == Fixup::Place::Far32;
        if (has_selector && is_raw_) throw Fault(fault::kNotFlat, std::format("module {}: at {:08x} the number of a segment is wanted, and a file without a header has no segments", p_.modules()[module].called(), linear));
        if (to.is_number) return put_fixed_name(image_, at, f, {value, to.frame}, plan_.is_like_link, p_.combined(module, segment).is_code);
        if (constexpr std::uint32_t kMost = 0xFFFF; f.place == Fixup::Place::Offset16 && !is_raw_ && offset + number_at(image_, at, 2) > kMost && static_cast<std::int32_t>(value) >= 0 && to.linear - to.frame * kParagraph > kMost)
            say_(fault::kNotInFrame, std::format("module {}: {:04x}:{:04x} is more than 64 KB behind the paragraph {:04x}, from which it is counted", p_.modules()[module].called(), to.linear / kParagraph, to.linear % kParagraph, to.frame));
        if (!has_selector) return add(at, f.place, offset);

        std::uint32_t selector_at = at;
        if (f.place != Fixup::Place::Selector) {
            const std::uint16_t own = p_.paragraph(where.loaded);
            const std::uint32_t there = place(value) + number_at(image_, at, 2);
            const bool is_in_code = p_.combined(module, segment).is_code && f.offset != 0;
            const bool may_be_near = !plan_.keeps_far_calls && f.place == Fixup::Place::Far16 && is_in_code && (is_com_ || to.frame == own);
            if (may_be_near && near_calls_.make_near(image_, 0, at, there)) return;
            const auto part = f.place == Fixup::Place::Far16 ? Fixup::Place::Offset16 : Fixup::Place::Offset32;
            add(at, part, offset);
            selector_at += size_of(part);
        }
        add(selector_at, Fixup::Place::Selector, to.frame);
        if (is_com_) return say_(kNoSegments, std::format("module {}: at {:04x}:{:04x} the number of a segment is wanted, which DOS does not put into a .com file", p_.modules()[module].called(), p_.paragraph(where.loaded), offset_of(where)));
        const std::uint16_t frame = plan_.is_like_link ? p_.paragraph(module, segment) : p_.paragraph(where.loaded);
        relocations_.emplace_back(frame, static_cast<std::uint16_t>(p_.first_address() + selector_at - frame * kParagraph));
    }
    // From the paragraph of its loaded segment on.
    std::uint32_t offset_of(const Location& at) const { return p_.linear(at) - p_.paragraph(at.loaded) * kParagraph; }
    // To what stands there.
    void add(std::uint32_t at, Fixup::Place what, std::uint32_t value) {
        const int size = static_cast<int>(size_of(what));
        if (what == Fixup::Place::HighByte) value >>= 8;
        put_at(image_, at, number_at(image_, at, size) + value, size);
    }

    // The file is the memory from the program's first instruction on: DOS puts it to 100h, and there the source has it begin.
    Bytes com() {
        const auto start = p_.start();
        if (start && p_.paragraph(start->loaded) != 0) say_(fault::kNoComStart, "the program starts in another segment than its first, which a .com file cannot do");
        if (p_.stack()) say_(kStackIgnored, "a .com file gets its stack from DOS: the one of the program is not used");
        constexpr std::size_t kMost = 0x10000 - 0x200;
        const std::size_t begin = start ? std::min<std::size_t>(p_.linear(*start), image_.size()) : 0;
        Bytes out(image_.begin() + static_cast<std::ptrdiff_t>(begin), image_.end());
        if (out.size() > kMost) say_(fault::kComTooLarge, "the program does not fit into a .com file");
        return out;
    }

    Bytes exe() {
        // (LINK 5.60's table stands directly behind the header, a word 1 between them, and its headers are whole sectors)
        constexpr std::size_t kHeader = 0x1C, kSector = 512, kFull = 0x40;
        const bool is_as_link = plan_.is_like_link;
        const std::size_t table = is_as_link ? kHeader + 2 : plan_.has_full_header ? kFull : kHeader + 4;
        Bytes rest;
        put(rest, is_as_link ? 1 : 0, 2);
        rest.resize(table - kHeader);
        for (const auto& [frame, offset] : relocations_) {
            put(rest, offset, 2);
            put(rest, frame, 2);
        }
        const std::size_t unit = is_as_link ? kSector : kParagraph;
        const std::size_t head = (kHeader + rest.size() + unit - 1) / unit * unit, end = head + image_.size();
        const auto stack = p_.stack();
        const auto start = p_.start();
        const std::uint16_t code = start ? p_.paragraph(start->loaded) : std::uint16_t{0};

        Bytes out = to_bytes("MZ");
        const std::size_t least = (memory_ - image_.size() + kParagraph - 1) / kParagraph, most = std::max<std::size_t>(least, plan_.most_memory);
        for (const std::size_t word : {end % kSector, (end + kSector - 1) / kSector, relocations_.size(), head / kParagraph, least, most,
                                       std::size_t{stack ? stack->segment : std::uint16_t{0}}, std::size_t{stack ? stack->end : std::uint16_t{0}}, std::size_t{0},
                                       std::size_t{start ? p_.linear(*start) - code * kParagraph : 0}, std::size_t{code}, table, std::size_t{0}})
            put(out, static_cast<std::uint32_t>(word), 2);
        append(out, rest);
        out.resize(head);
        append(out, image_);
        return out;
    }

    const Program& p_;
    const Plan& plan_;
    const Program::Say& say_;
    bool is_com_, is_raw_;
    NearCalls near_calls_;
    std::uint32_t memory_ = 0;
    Bytes image_;
    std::vector<std::pair<std::uint16_t, std::uint16_t>> relocations_;          // paragraph and offset
};

}  // namespace

Bytes dos_program(const Program& program, const Program::Say& say) { return Writer(program, say).run(); }

}  // namespace cb::build::linking
