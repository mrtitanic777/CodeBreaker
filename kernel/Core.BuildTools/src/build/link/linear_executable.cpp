#include "build/link/linear_executable.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "build/link/fault.hpp"
#include "build/link/output.hpp"

namespace cb::build::linking {
namespace {

constexpr std::uint8_t kStop = 0xCC;                // LINK fills the gaps in code with it
constexpr std::uint32_t kPage = 0x1000, kHeaderSize = 0xC4, kObjectSize = 24;

// Of an object.
namespace object_flags {
constexpr std::uint32_t kReadable = 1, kWritable = 2, kExecutable = 4, kDiscardable = 0x10, kShared = 0x20, kPreload = 0x40, kResident = 0x200, kNeeds16 = 0x1000, k32 = 0x2000, kConforming = 0x4000, kPrivileged = 0x8000;
}
// What stands at the place that a relocation names, and how its target is written.
namespace relocation {
constexpr std::uint8_t kByte = 0, kSelector = 2, kFar16 = 3, kOffset16 = 5, kFar32 = 6, kOffset32 = 7, kRelative32 = 8;
constexpr std::uint8_t kWideOffset = 0x10, kWideObject = 0x40;
}
// Of the file.
namespace module_flags {
constexpr std::uint32_t kLibrary = 0x8000, kStatic = 0x28000, kDynamic = 0x38000;
}

std::uint32_t pages(std::uint32_t size) { return (size + kPage - 1) / kPage; }

class Writer {
public:
    Writer(const Program& program, ByteView stub) : p_(program), plan_(program.plan()), stub_(stub), is_like_link_(plan_.is_like_link_32) {}

    Bytes run() {
        for (const LoadedSegment& l : p_.loaded()) {
            bytes_.emplace_back(l.size, is_like_link_ && l.is_code ? kStop : std::uint8_t{0});
            relocations_.emplace_back(pages(l.size));
        }
        for (const CombinedSegment& c : p_.segments())
            for (const CombinedSegment::Part& part : c.parts) {
                const ObjectSegment& s = p_.modules()[part.module].segments[part.segment];
                const auto to = bytes_[c.loaded].begin() + c.offset + part.offset;
                std::fill_n(to, s.size, std::uint8_t{0});
                std::ranges::copy(s.bytes, to);
            }
        const auto fix_all = [&](std::size_t m, std::size_t s) {
            for (const Fixup& f : p_.modules()[m].segments[s].fixups) fix(m, s, f);
        };
        if (is_like_link_) {                                    // (in the order of the file)
            for (const CombinedSegment& c : p_.segments())
                for (const CombinedSegment::Part& part : c.parts) fix_all(part.module, part.segment);
        } else {
            for (std::size_t m = 0; m < p_.modules().size(); ++m)
                for (std::size_t s = 0; s < p_.modules()[m].segments.size(); ++s)
                    if (!p_.is_left_out(m, s)) fix_all(m, s);
        }
        for (std::size_t i = 0; i < bytes_.size(); ++i) bytes_[i].resize(p_.loaded()[i].stored);
        find_exports();
        return write();
    }

private:
    struct Export {
        PlannedExport what;
        std::uint32_t ordinal = 0;
        Location at;
    };

    void find_exports() {
        std::uint32_t last = 0;
        // (LINK numbers them as they come, whatever numbers they were given)
        const auto number_said = [&](const PlannedExport& e) { return is_like_link_ ? std::nullopt : e.ordinal; };
        for (const bool with_ordinal : {true, false})
            for (const PlannedExport& e : plan_.exports) {
                if (number_said(e).has_value() != with_ordinal) continue;
                const Symbol* const s = p_.symbol(e.internal);
                const auto at = s == nullptr ? std::nullopt : p_.location(*s);
                if (!at) throw Fault(fault::kNoExport, std::format("the export {} is nowhere", e.internal));
                exports_.push_back({e, number_said(e).value_or(last + 1), *at});
                last = std::max(last, exports_.back().ordinal);
            }
        std::ranges::stable_sort(exports_, {}, &Export::ordinal);
        // (SBAWE has a second, numbered 2 behind the block's 1; nothing less than all of them numbered from 1 on is taken for that)
        bool are_numbered = !exports_.empty();
        for (std::size_t i = 0; i < exports_.size(); ++i) are_numbered = are_numbered && exports_[i].what.ordinal == i + 1;
        if (!is_like_link_ && exports_.size() != 1 && !are_numbered) throw Fault(fault::kNotOneExport, "a driver has one export, the block that describes it, and no other");
    }

    void fix(std::size_t module, std::size_t segment, const Fixup& f) {
        const Location at = p_.location(module, segment, f.offset);
        std::optional<Location> target;
        std::uint32_t number = f.displacement;
        switch (f.target.kind) {
        case Reference::Kind::Segment: target = p_.location(module, f.target.index, 0); break;
        case Reference::Kind::Group:
            if (const auto group = p_.group(p_.modules()[module].groups[f.target.index].name)) target = Location{*group, 0};
            break;
        case Reference::Kind::External: {
            const Symbol& s = p_.external(module, f.target.index);
            if (!s.place) return;                       // (undefined, and that was allowed)
            target = p_.location(s);
            if (!target) number += s.place->offset;
            break;
        }
        }
        Bytes& bytes = bytes_[at.loaded];
        const int size = static_cast<int>(size_of(f.place));
        const auto add = [&](std::uint32_t v) { put_at(bytes, at.offset, number_at(bytes, at.offset, size) + v, size); };
        if (!target) return add(f.is_relative ? number - at.offset - size_of(f.place) : number);
        const std::uint32_t to = target->offset + number;
        if (f.place == Fixup::Place::FromSection32) return add(to);
        if (f.is_relative && target->loaded == at.loaded) return add(to - at.offset - size_of(f.place));

        const std::uint8_t kind = kind_of(f, module);
        std::optional<std::uint32_t> offset;
        if (kind != relocation::kSelector) offset = to + number_at(bytes, at.offset, std::min(size, 4));
        // (what stands there does not count for the loader; as the linkers leave it)
        if (!f.is_relative && offset) put_at(bytes, at.offset, *offset, std::min(size, 4));
        else if (is_like_link_ && offset) put_at(bytes, at.offset, *offset - at.offset - size_of(f.place), size);
        relocate(at, size, kind, target->loaded, offset);
    }
    std::uint8_t kind_of(const Fixup& f, std::size_t module) const {
        if (f.is_relative && size_of(f.place) == 4) return relocation::kRelative32;
        switch (f.is_relative ? Fixup::Place::FromBase32 : f.place) {
        case Fixup::Place::LowByte: return relocation::kByte;
        case Fixup::Place::Selector: return relocation::kSelector;
        case Fixup::Place::Far16: return relocation::kFar16;
        case Fixup::Place::Offset16: return relocation::kOffset16;
        case Fixup::Place::Far32: return relocation::kFar32;
        case Fixup::Place::Offset32: return relocation::kOffset32;
        default: throw Fault(fault::kNotSupported, std::format("module {}: a kind of address that a driver does not have", p_.modules()[module].called()));
        }
    }
    // Each page has its relocations; one that goes over the end of a page stands in the next one too, there with a place before its beginning.
    void relocate(const Location& at, int size, std::uint8_t kind, std::size_t object, std::optional<std::uint32_t> offset) {
        using namespace relocation;
        constexpr std::uint32_t kMostWord = 0xFFFF, kMostByte = 0xFF;
        const std::uint32_t page = at.offset / kPage, in_page = at.offset % kPage;
        const auto write = [&](std::uint32_t to_page, std::uint32_t place) {
            Bytes& out = relocations_[at.loaded][to_page];
            const std::uint32_t number = static_cast<std::uint32_t>(object) + 1;
            const bool is_wide = offset && *offset > kMostWord;
            put(out, kind, 1);
            put(out, (is_wide ? kWideOffset : 0) | (number > kMostByte ? kWideObject : 0), 1);
            put(out, place, 2);
            put(out, number, number > kMostByte ? 2 : 1);
            if (offset) put(out, *offset, is_wide ? 4 : 2);
        };
        write(page, in_page);
        if (in_page + static_cast<std::uint32_t>(size) > kPage) write(page + 1, in_page - kPage);
    }

    std::uint32_t flags_of(std::size_t i) const {
        using namespace object_flags;
        const LoadedSegment& l = p_.loaded()[i];
        const SegmentTraits& t = l.traits;
        const bool is_read_only = t.is_read_only.value_or(false);
        std::uint32_t v = l.is_32 ? k32 : kNeeds16;
        const auto put_flag = [&](bool on, std::uint32_t flag) {
            if (on) v |= flag;
        };
        put_flag(l.is_code, kExecutable);
        put_flag(!l.is_code || !is_read_only, kReadable);
        put_flag(!l.is_code && !is_read_only, kWritable);
        put_flag(t.is_discardable.value_or(false), kDiscardable);
        put_flag(t.is_shared.value_or(false), kShared);
        put_flag(is_preloaded(i), kPreload);
        put_flag(t.is_resident.value_or(false), kResident);
        put_flag(t.is_conforming.value_or(false), kConforming);
        put_flag(t.is_io_privileged.value_or(false), kPrivileged);
        return v;
    }
    // (wlink loads all at once that nobody said anything about)
    bool is_preloaded(std::size_t i) const { return p_.loaded()[i].traits.is_preloaded.value_or(!is_like_link_); }
    // Four letters: of the section, or else of the class.
    std::string name_of(std::size_t i) const {
        constexpr std::size_t kLetters = 4;
        const LoadedSegment& l = p_.loaded()[i];
        std::string name = l.name;
        if (!is_like_link_) {
            const auto first = std::ranges::find_if(l.combined, [&](std::size_t c) { return p_.segments()[c].size != 0; });
            if (first != l.combined.end()) name = p_.segments()[*first].class_name;
        }
        name.resize(kLetters, '\0');
        return name;
    }
    // What is there of the object in the file.
    std::uint32_t stored(std::size_t i) const { return static_cast<std::uint32_t>(bytes_[i].size()); }

    static constexpr std::uint32_t kMost = 0xFF, kOffsets32 = 3;
    static constexpr std::uint8_t kExported = 1, kSharedData = 2;
    // Runs of ordinals in one object: count, kind, object, and for each its flags and offset. A run of kind 0 stands for numbers that are free.
    Bytes entries() const {
        if (is_like_link_ || exports_.size() > 1) return entries_of_link();        // (SBAWE was linked so, in the place of pages and with the flags of the others)
        Bytes out;
        std::uint32_t last = 0;
        for (std::size_t i = 0; i < exports_.size();) {
            for (std::uint32_t free = exports_[i].ordinal - last - 1; free != 0;) {
                const std::uint32_t some = std::min(free, kMost);
                put(out, some, 2);
                free -= some;
            }
            std::size_t end = i + 1;
            while (end < exports_.size() && end - i < kMost && exports_[end].at.loaded == exports_[i].at.loaded && exports_[end].ordinal == exports_[end - 1].ordinal + 1) ++end;
            put(out, static_cast<std::uint32_t>(end - i), 1);
            put(out, kOffsets32, 1);
            put(out, static_cast<std::uint32_t>(exports_[i].at.loaded) + 1, 2);
            last = exports_[end - 1].ordinal;
            for (; i < end; ++i) {
                put(out, kExported | kSharedData, 1);
                put(out, exports_[i].at.offset, 4);
            }
        }
        out.push_back(0);
        return out;
    }
    // LINK 2.50 puts together what is in one object, wherever it stands among the exports, and a 0 behind each entry, not behind the table.
    // (By the format only the first of a run can be read so.)
    Bytes entries_of_link() const {
        std::vector<std::size_t> objects;
        for (const Export& e : exports_)
            if (std::ranges::find(objects, e.at.loaded) == objects.end()) objects.push_back(e.at.loaded);
        Bytes out;
        for (const std::size_t object : objects) {
            const auto is_here = [&](const Export& e) { return e.at.loaded == object; };
            put(out, static_cast<std::uint32_t>(std::ranges::count_if(exports_, is_here)), 1);
            put(out, kOffsets32, 1);
            put(out, static_cast<std::uint32_t>(object) + 1, 2);
            for (const Export& e : exports_)
                if (is_here(e)) {
                    put(out, kExported | kSharedData, 1);
                    put(out, e.at.offset, 4);
                    out.push_back(0);
                }
        }
        return out;
    }
    // The table that stays in memory begins with the driver's name, the other one with its description.
    Bytes names(bool are_resident) const {
        Bytes out;
        std::uint32_t count = 0;
        // (LINK writes how many names stand before it)
        const auto put_name = [&](std::string_view name, std::uint32_t ordinal) {
            put_text(out, name);
            put(out, is_like_link_ ? count++ : ordinal, 2);
        };
        const std::string& first = are_resident ? plan_.module_name : plan_.description;
        if (are_resident || !first.empty()) put_name(first, 0);
        for (const Export& e : exports_)
            if ((!is_like_link_ && (e.what.is_resident || !e.what.ordinal)) == are_resident) put_name(e.what.name, e.ordinal);
        out.push_back(0);
        return out;
    }

    // What the driver says of itself: the device's number, and the version of the kit that it was made with.
    struct Device {
        std::uint32_t number = 0, kit = 0;
        bool is_dynamic = false;
    };
    Device device() const {
        constexpr std::uint32_t kKitOfLink = 0x30B;
        if (is_like_link_) return {.kit = kKitOfLink};
        constexpr std::size_t kSize = 12, kKit = 4, kNumber = 6, kFlags = 10;
        constexpr std::uint32_t kIsDynamic = 0x8000;
        Bytes block(kSize);
        const Location at = exports_.front().at;
        const Bytes& bytes = bytes_[at.loaded];
        if (at.offset < bytes.size()) std::copy_n(bytes.begin() + at.offset, std::min(kSize, bytes.size() - at.offset), block.begin());
        return {number_at(block, kNumber, 2), number_at(block, kKit, 2), (number_at(block, kFlags, 2) & kIsDynamic) != 0};
    }
    std::uint32_t flags(const Device& device) const {
        const bool is_dynamic = plan_.is_dynamic_driver.value_or(device.is_dynamic);
        if (is_like_link_ && !plan_.is_dynamic_driver) return module_flags::kLibrary;       // (a device of Windows 3.x)
        return is_dynamic ? module_flags::kDynamic : module_flags::kStatic;
    }

    Bytes write() const {
        const std::size_t count = p_.loaded().size();
        const Device device = this->device();
        Bytes out(stub_.begin(), stub_.end());
        fill_up_to(out, 0x80);
        const std::size_t le = out.size();
        out.resize(le + kHeaderSize);
        const auto here = [&] { return static_cast<std::uint32_t>(out.size() - le); };
        std::map<std::size_t, std::uint32_t> head;                      // by the place in the header

        std::uint32_t page_count = 0, preloaded = 0;
        head[0x40] = here();
        for (std::size_t i = 0; i < count; ++i) {
            const std::uint32_t mine = pages(stored(i));
            const bool has_place = is_like_link_ && !plan_.is_dynamic_driver;               // (LINK gives it to a device of Windows 3.x)
            for (const std::uint32_t v : {p_.loaded()[i].size, has_place ? static_cast<std::uint32_t>(i + 1) * 0x10000 : 0, flags_of(i), page_count + 1, mine}) put(out, v, 4);
            for (const char c : name_of(i)) out.push_back(static_cast<std::uint8_t>(c));
            page_count += mine;
            if (is_preloaded(i)) preloaded += mine;
        }
        // (LINK leaves the room of the sections that nobody refers to)
        if (is_like_link_) out.resize(out.size() + p_.sections_left_out() * kObjectSize);
        head[0x44] = static_cast<std::uint32_t>(count);
        head[0x14] = page_count;
        head[0x48] = here();
        for (std::uint32_t page = 1; page <= page_count; ++page)
            for (const int shift : {16, 8, 0, 24}) out.push_back(static_cast<std::uint8_t>(page >> shift));
        head[0x58] = here();
        append(out, names(true));
        head[0x5C] = here();
        append(out, entries());
        head[0x38] = here() - head[0x40];

        head[0x68] = here();
        Bytes records;
        for (std::size_t i = 0; i < count; ++i)
            for (std::uint32_t page = 0; page < pages(stored(i)); ++page) {
                put(out, static_cast<std::uint32_t>(records.size()), 4);
                append(records, relocations_[i][page]);
            }
        put(out, static_cast<std::uint32_t>(records.size()), 4);
        head[0x6C] = here();
        append(out, records);
        head[0x70] = here();                                            // (no other modules, and no names of theirs)
        head[0x78] = here();
        head[0x30] = here() - head[0x68];

        constexpr std::uint32_t kSector = 0x200;                        // (where most drivers of Windows 95 have their pages; LINK 2.50 begins a whole page)
        fill_up_to(out, is_like_link_ ? kPage : kSector);
        head[0x80] = static_cast<std::uint32_t>(out.size());
        std::uint32_t last = 0;
        for (std::size_t i = 0; i < count; ++i) {
            if (stored(i) == 0) continue;
            if (last != 0) out.resize(out.size() + kPage - last);
            append(out, bytes_[i]);
            last = stored(i) % kPage;
        }
        head[0x2C] = last == 0 ? kPage : last;
        head[0x84] = preloaded;
        constexpr std::uint32_t kAlignmentOfLink = 4;
        if (is_like_link_) fill_up_to(out, kAlignmentOfLink);
        head[0x88] = static_cast<std::uint32_t>(out.size());
        const Bytes others = names(false);
        append(out, others);
        head[0x8C] = static_cast<std::uint32_t>(others.size());

        constexpr std::uint32_t k386 = 2, kWindows = 4;
        head[0x08] = k386 | kWindows << 16;
        head[0x10] = flags(device);
        head[0x28] = kPage;
        if (const auto start = p_.start()) {
            head[0x18] = static_cast<std::uint32_t>(start->loaded) + 1;
            head[0x1C] = start->offset;
        }
        if (const auto data = p_.group("DGROUP"); data && !is_like_link_) head[0x94] = static_cast<std::uint32_t>(*data) + 1;
        head[0xC0] = device.number | device.kit << 16;
        put_at(out, le, 'L' | 'E' << 8, 2);
        for (const auto& [at, value] : head) put_at(out, le + at, value, 4);
        if (le >= 0x40) put_at(out, 0x3C, static_cast<std::uint32_t>(le), 4);
        return out;
    }

    const Program& p_;
    const Plan& plan_;
    ByteView stub_;
    bool is_like_link_;
    std::vector<Bytes> bytes_;                                          // of each loaded segment
    std::vector<std::vector<Bytes>> relocations_;                       // and of each of its pages
    std::vector<Export> exports_;
};

}  // namespace

Bytes linear_executable(const Program& program, ByteView stub) { return Writer(program, stub).run(); }

}  // namespace cb::build::linking
