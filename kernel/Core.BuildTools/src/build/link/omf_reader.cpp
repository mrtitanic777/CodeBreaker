#include "build/link/omf_reader.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <map>

#include "build/link/fault.hpp"
#include "build/link/output.hpp"

namespace cb::build::linking {
namespace {

// Kinds of records; the odd number after each is the same record with 32-bit offsets.
enum class RecordKind : std::uint8_t {
    ModuleBegin = 0x80, Comment = 0x88, ModuleEnd = 0x8A, Externals = 0x8C, Types = 0x8E, Publics = 0x90, Lines = 0x94, Names = 0x96, Segment = 0x98, Group = 0x9A, Fixups = 0x9C,
    Data = 0xA0, RepeatedData = 0xA2, Commons = 0xB0, LocalExternals = 0xB4, LocalPublics = 0xB6, ApartExternals = 0xBC, Apart = 0xC2, ApartLines = 0xC4, Patches = 0xB2, ApartPatches = 0xC8, Aliases = 0xC6, LocalNames = 0xCA, Version = 0xCC, OfOthers = 0xCE,
};
enum class CommentKind : std::uint8_t { LibraryOld = 0x81, DosOrder = 0x9E, LibrarySearch = 0x9F, LinkerWords = 0xA0, WeakExternal = 0xA8, DataInCode = 0xFD };
constexpr std::uint8_t kImport = 1, kExport = 2;                                // of the linker's words
constexpr std::uint8_t kByOrdinal = 0x80, kResident = 0x40, kNoData = 0x20, kParameters = 0x1F;       // of an export
constexpr std::uint8_t kFarCommon = 0x61, kNearCommon = 0x62;

class Reader {
public:
    Reader(ByteView bytes, const std::string& file) : bytes_(bytes) { module_.file = module_.name = file; }

    ObjectModule run() {
        for (std::size_t at = 0; !ended_;) {
            if (at + 4 > bytes_.size()) damaged("it ends without its last record");
            const std::uint8_t kind = bytes_[at];
            const std::size_t size = bytes_[at + 1] | static_cast<std::size_t>(bytes_[at + 2]) << 8;
            if (size == 0 || at + 3 + size > bytes_.size()) damaged("a record is longer than the file");
            record_ = bytes_.subspan(at + 3, size - 1);
            next_ = 0;
            is_32_ = (kind & 1) != 0;
            one(static_cast<RecordKind>(kind & 0xFE));
            at += 3 + size;
        }
        return std::move(module_);
    }

private:
    [[noreturn]] void damaged(const std::string& why) const { throw Fault(fault::kBadObject, std::format("{} is not an object file that can be read: {}", module_.file, why)); }

    bool at_end() const { return next_ >= record_.size(); }
    std::uint32_t number(int size) {
        if (next_ + static_cast<std::size_t>(size) > record_.size()) damaged("a record ends too early");
        std::uint32_t v = 0;
        for (int i = 0; i < size; ++i) v |= static_cast<std::uint32_t>(record_[next_++]) << (8 * i);
        return v;
    }
    std::uint8_t byte() { return static_cast<std::uint8_t>(number(1)); }
    std::uint32_t offset() { return number(is_32_ ? 4 : 2); }
    std::size_t index() {
        const std::uint8_t first = byte();
        return (first & 0x80) == 0 ? first : static_cast<std::size_t>(first & 0x7F) << 8 | byte();
    }
    std::string name() {
        const std::size_t size = byte();
        if (next_ + size > record_.size()) damaged("a name is longer than its record");
        const std::string_view text = as_text(record_.subspan(next_, size));
        next_ += size;
        return std::string(text);
    }
    std::string name_at(std::size_t index) {
        if (index > names_.size()) damaged("a name that is not there");
        return index == 0 ? std::string() : names_[index - 1];
    }
    // The number of a segment, and where it is in the module's list: what stands apart is in the list as well.
    std::size_t segment_place(std::size_t index) { return segments_[place(index, segments_.size())]; }
    // An index as records have it, from 1 on, for a list that begins at 0.
    std::size_t place(std::size_t index, std::size_t count) {
        if (index == 0 || index > count) damaged("a number of a list that is not there");
        return index - 1;
    }

    void one(RecordKind kind) {
        switch (kind) {
        case RecordKind::ModuleBegin: begin(); break;
        case RecordKind::ModuleEnd: end(); break;
        case RecordKind::Comment: comment(); break;
        case RecordKind::Names:
        case RecordKind::LocalNames:
            while (!at_end()) names_.push_back(name());
            break;
        case RecordKind::Segment: segment(); break;
        case RecordKind::Group: group(); break;
        case RecordKind::Externals:
        case RecordKind::LocalExternals:
            while (!at_end()) {
                ExternalName e{.name = name(), .is_local = kind == RecordKind::LocalExternals};
                // (a type that is not there is one of the debugger's)
                if (const std::size_t type = index(); type != 0 && type <= types_.size()) {
                    e.common_size = types_[type - 1].size;
                    e.is_far_common = types_[type - 1].is_far;
                }
                module_.externals.push_back(std::move(e));
            }
            break;
        case RecordKind::Types: type(); break;
        case RecordKind::Commons: commons(); break;
        case RecordKind::Publics:
        case RecordKind::LocalPublics: publics(kind == RecordKind::LocalPublics); break;
        case RecordKind::Data: data(); break;
        case RecordKind::RepeatedData: repeated_data(); break;
        case RecordKind::Fixups: fixups(); break;
        case RecordKind::Apart: apart(); break;
        case RecordKind::ApartExternals:
            while (!at_end()) {
                module_.externals.push_back({.name = name_at(index())});
                index();
            }
            break;
        case RecordKind::Patches:
        case RecordKind::ApartPatches: patches(kind == RecordKind::ApartPatches); break;
        case RecordKind::Aliases:
            while (!at_end()) {
                std::string alias = name();
                module_.aliases.push_back({std::move(alias), name()});
            }
            break;
        case RecordKind::Version:
        case RecordKind::OfOthers: break;
        case RecordKind::Lines: lines(); break;
        case RecordKind::ApartLines: lines_apart(); break;
        default: damaged(std::format("a record of the kind {:02X}h", static_cast<unsigned>(kind)));
        }
    }

    // Another one in the middle of the module says what file the lines from there on are of.
    void begin() {
        source_ = name();
        if (!has_begun_) module_.name = source_;
        has_begun_ = true;
    }
    void lines() {
        index();                            // (the group: the segment says it as well)
        lines_of(segment_place(index()));
    }
    void lines_apart() {
        byte();                             // (whether they go on: they do so by themselves)
        const auto of = apart_by_name_.find(index());
        if (of == apart_by_name_.end()) damaged("lines of what is not there");
        lines_of(of->second);
    }
    void lines_of(std::size_t segment) {
        std::vector<LineRun>& runs = module_.line_runs;
        while (!at_end()) {
            const auto line = static_cast<std::uint16_t>(number(2));
            const std::uint32_t at = offset();
            if (at > module_.segments[segment].size) damaged("a line behind the end of its segment");
            if (runs.empty() || runs.back().segment != segment || runs.back().file != source_) runs.push_back({.file = source_, .segment = segment, .end = 0, .lines = {}});
            runs.back().lines.push_back({at, line});
            runs.back().end = std::max(runs.back().end, at + 1);
        }
    }

    // Types and symbols stand in segments of their own. Fixups say where the symbols are.
    void take_debug_parts() {
        for (ObjectSegment& s : module_.segments) {
            const bool has_symbols = s.name == "$$SYMBOLS" && s.class_name == "DEBSYM";
            if (!has_symbols && (s.name != "$$TYPES" || s.class_name != "DEBTYP")) continue;
            s.is_for_debuggers = true;
            DebugPart part{.kind = has_symbols ? DebugPart::Kind::Symbols : DebugPart::Kind::Types, .bytes = std::move(s.bytes), .places = {}, .with = std::nullopt};
            for (const Fixup& f : s.fixups) add_places(f, part);
            s.bytes.clear();
            s.fixups.clear();
            s.size = 0;
            module_.debug_parts.push_back(std::move(part));
        }
    }
    void add_places(const Fixup& f, DebugPart& part) const {
        using What = DebugPart::Place::What;
        DebugPart::Place p{.what = What::Offset, .offset = f.offset, .size = 2, .symbol = {}, .segment = f.target.index, .displacement = f.displacement};
        if (f.target.kind == Reference::Kind::Group) damaged("a symbol for debuggers that is in a group");
        if (f.target.kind == Reference::Kind::External) {
            const ExternalName& to = module_.externals[f.target.index];
            // (what is the module's own, or stands apart: another module may have that as well, and then this one's is not in the program)
            const auto local = std::ranges::find_if(module_.publics, [&](const PublicName& n) { return n.segment && n.name == to.name && (n.is_local || module_.segments[*n.segment].apart); });
            if (local != module_.publics.end()) {
                p.segment = *local->segment;
                p.displacement += local->offset;
            } else {
                p.symbol = to.name;
            }
        }
        const auto add_one = [&](What what, std::uint32_t at, std::uint8_t size) {
            p.what = what;
            p.offset = f.offset + at;
            p.size = size;
            part.places.push_back(p);
        };
        switch (f.place) {
        case Fixup::Place::Offset16: return add_one(What::Offset, 0, 2);
        case Fixup::Place::Offset32: return add_one(What::Offset, 0, 4);
        case Fixup::Place::Selector: return add_one(What::Section, 0, 2);
        case Fixup::Place::Far16:
            add_one(What::Offset, 0, 2);
            return add_one(What::Section, 2, 2);
        case Fixup::Place::Far32:
            add_one(What::Offset, 0, 4);
            return add_one(What::Section, 4, 2);
        default: damaged("a fixup's kind in what is for debuggers");
        }
    }

    std::uint32_t alignment_of(unsigned number) const {
        constexpr std::array<std::uint32_t, 7> kAlignments = {1, 1, 2, 16, 256, 4, 4096};
        if (number >= kAlignments.size()) damaged("a segment's alignment");
        return kAlignments[number];
    }
    void segment() {
        ObjectSegment s;
        const std::uint8_t how = byte();
        const unsigned alignment = how >> 5;
        s.alignment = alignment_of(alignment);
        if (alignment == 0) {
            s.paragraph = static_cast<std::uint16_t>(number(2));
            byte();
        }
        switch ((how >> 2) & 7) {
        case 0: s.joining = ObjectSegment::Joining::Private; break;
        case 5: s.joining = ObjectSegment::Joining::Stack; break;
        case 6: s.joining = ObjectSegment::Joining::Common; break;
        default: s.joining = ObjectSegment::Joining::Public; break;
        }
        s.is_32 = (how & 1) != 0;
        s.size = offset();
        if ((how & 2) != 0 && s.size == 0 && !is_32_) s.size = 0x10000;        // (exactly 64 KB does not fit its field)
        s.name = name_at(index());
        s.class_name = name_at(index());
        segments_.push_back(module_.segments.size());
        module_.segments.push_back(std::move(s));
    }
    void group() {
        ObjectGroup g{.name = name_at(index()), .segments = {}};
        while (!at_end()) {
            if (byte() != 0xFF) damaged("a group of something else than segments");
            g.segments.push_back(segment_place(index()));
        }
        module_.groups.push_back(std::move(g));
    }
    void publics(bool is_local) {
        index();                            // (the group: the segment says it as well)
        const std::size_t segment = index();
        const auto paragraph = static_cast<std::uint16_t>(segment == 0 ? number(2) : 0);
        while (!at_end()) {
            PublicName p{.name = name(), .segment = std::nullopt, .offset = offset(), .is_local = is_local, .paragraph = paragraph};
            if (segment != 0) p.segment = segment_place(segment);
            index();
            module_.publics.push_back(std::move(p));
        }
    }
    std::uint32_t common_length() {
        const std::uint8_t first = byte();
        return first <= 0x80 ? first : first == 0x81 ? number(2) : first == 0x84 ? number(3) : number(4);
    }
    void commons() {
        while (!at_end()) {
            ExternalName e{.name = name()};
            index();
            e.is_far_common = byte() == kFarCommon;
            e.common_size = common_length();
            if (e.is_far_common) *e.common_size *= common_length();
            module_.externals.push_back(std::move(e));
        }
    }

    // As compilers before Microsoft C 5 gave a variable without a value: an external name with a type that says its size, a near one's in bits, a far
    // one's as so many of another type.
    void type() {
        name();
        byte();
        CommonType t;
        const std::uint8_t kind = at_end() ? std::uint8_t{0} : byte();
        if (kind == kNearCommon) {
            byte();                         // (an array, a structure or one value)
            t.size = (common_length() + 7) / 8;
        } else if (kind == kFarCommon) {
            byte();                         // (always an array)
            const std::uint32_t count = common_length();
            t.is_far = true;
            t.size = count * types_[place(index(), types_.size())].size.value_or(0);
        }
        types_.push_back(t);
    }

    ObjectSegment& data_segment() {
        const std::size_t at = segment_place(index());
        data_segment_ = at;
        data_at_ = offset();
        return module_.segments[at];
    }
    static void put(ObjectSegment& s, std::uint32_t at, ByteView bytes) {
        if (s.bytes.size() < at + bytes.size()) s.bytes.resize(at + bytes.size());
        std::ranges::copy(bytes, s.bytes.begin() + at);
    }
    // Numbers that are added to what is there: the compiler knew them only after it had written the bytes.
    void patches(bool is_apart) {
        std::size_t segment = 0;
        int size = 0;
        const auto read_size = [&] {
            const std::uint8_t place = byte();
            size = place == 0 ? 1 : place == 1 ? 2 : place == 9 || place == 2 ? 4 : 0;
            if (size == 0) damaged("a patch of an unknown size");
        };
        if (is_apart) {
            read_size();
            const auto of = apart_by_name_.find(index());
            if (of == apart_by_name_.end()) damaged("a patch of what is not there");
            segment = of->second;
        } else {
            segment = segment_place(index());
            read_size();
        }
        while (!at_end()) {
            const std::uint32_t at = offset(), value = offset();
            Bytes& bytes = module_.segments[segment].bytes;
            if (at + static_cast<std::size_t>(size) > bytes.size()) damaged("a patch behind the end of its data");
            put_at(bytes, at, number_at(bytes, at, size) + value, size);
        }
    }

    // One name with its bytes, or more bytes of the last such name.
    void apart() {
        constexpr std::uint8_t kGoesOn = 1, kIsRepeated = 2, kIsLocal = 4;
        const std::uint8_t how = byte(), attributes = byte(), alignment = byte();
        const std::uint32_t at = offset();
        index();                            // (its type)
        const unsigned room = attributes & 15;
        std::size_t base = 0;
        if (room == 0) {
            index();                        // (the group: the segment says it as well)
            if (base = index(); base == 0) damaged("a function apart that stands at a fixed place");
        }
        const std::size_t name = index();
        if ((how & kGoesOn) == 0) {
            const std::string called = name_at(name);
            ObjectSegment s{.apart = Apart{.name = called, .choice = static_cast<Apart::Choice>(attributes >> 4 & 3), .is_local = (how & kIsLocal) != 0}};
            if (room == 0) {
                const ObjectSegment& in = module_.segments[segment_place(base)];
                s.name = in.name;
                s.class_name = in.class_name;
                s.alignment = in.alignment;
                s.is_32 = in.is_32;
                apart_in_.emplace_back(module_.segments.size(), segment_place(base));
            } else {
                const bool is_code = (room & 1) != 0;
                s.apart->room = is_code ? Apart::Room::FarCode : Apart::Room::FarData;
                s.class_name = is_code ? "CODE" : "FAR_DATA";
                s.is_32 = room > 2;
                s.alignment = s.is_32 ? 4 : 2;      // (when it gives none; 2 is LINK 5.60's)
            }
            if (alignment != 0) s.alignment = alignment_of(alignment);
            module_.publics.push_back({.name = called, .segment = module_.segments.size(), .is_local = s.apart->is_local});
            apart_by_name_.insert_or_assign(name, module_.segments.size());
            module_.segments.push_back(std::move(s));
        }
        const auto mine = apart_by_name_.find(name);
        if (mine == apart_by_name_.end()) damaged("more of a function that has not begun");
        data_segment_ = mine->second;
        data_at_ = at;
        copies_.clear();
        Bytes repeated;
        if ((how & kIsRepeated) != 0) {
            repeated_from_ = next_;
            while (!at_end()) block(repeated);
        }
        const ByteView bytes = (how & kIsRepeated) != 0 ? ByteView(repeated) : record_.subspan(next_);
        ObjectSegment& s = module_.segments[data_segment_];
        put(s, at, bytes);
        s.size = std::max(s.size, static_cast<std::uint32_t>(at + bytes.size()));
    }
    void data() {
        ObjectSegment& s = data_segment();
        const ByteView bytes = record_.subspan(next_);
        if (data_at_ + bytes.size() > s.size) damaged("bytes behind the end of their segment");
        put(s, data_at_, bytes);
        copies_.clear();
    }
    // One block of repeated data: a count, then blocks or bytes. Where each byte came to stand is kept for the fixups.
    void block(Bytes& out) {
        const std::uint32_t times = offset(), blocks = number(2);
        const std::size_t begin = next_;
        for (std::uint32_t i = 0; i < times; ++i) {
            next_ = begin;
            if (blocks != 0) {
                for (std::uint32_t b = 0; b < blocks; ++b) block(out);
            } else {
                for (std::size_t n = byte(); n != 0; --n) {
                    copies_.emplace_back(static_cast<std::uint32_t>(next_ - repeated_from_), static_cast<std::uint32_t>(out.size()));
                    out.push_back(byte());
                }
            }
            if (out.size() > 0x1000000) damaged("repeated data without end");
        }
    }
    void repeated_data() {
        ObjectSegment& s = data_segment();
        repeated_from_ = next_;
        copies_.clear();
        Bytes all;
        while (!at_end()) block(all);
        if (data_at_ + all.size() > s.size) damaged("bytes behind the end of their segment");
        put(s, data_at_, all);
    }

    // The method and the number of a target or a frame, or the thread that has them.
    struct Method {
        unsigned method = 0;
        std::size_t index = 0;
    };
    Reference reference(const Method& m) {
        switch (m.method) {
        case 0: return {Reference::Kind::Segment, segment_place(m.index)};
        case 1: return {Reference::Kind::Group, place(m.index, module_.groups.size())};
        case 2: return {Reference::Kind::External, place(m.index, module_.externals.size())};
        default: damaged("a fixup's target");
        }
    }
    // What stands behind a fixup's place: frame, target and displacement.
    void target_of(Fixup& f) {
        const std::uint8_t how = byte();
        const auto read = [&](bool is_thread, unsigned method, const std::array<Method, 4>& threads) {
            if (is_thread) return threads[method & 3];
            Method m{.method = method};
            if (method < 3) m.index = index();
            return m;
        };
        const Method frame = read((how & 0x80) != 0, (how >> 4) & 7, frames_);
        const Method target = read((how & 8) != 0, how & 3, targets_);
        f.target = reference(target);
        if (frame.method < 3) f.frame = reference(frame);
        else if (frame.method == 4) f.frame = Reference{Reference::Kind::Segment, data_segment_};
        if ((how & 4) == 0) f.displacement = offset();
    }
    void fixups() {
        while (!at_end()) {
            const std::uint8_t first = byte();
            if ((first & 0x80) == 0) {      // (a thread: what the next fixups have in common)
                Method m{.method = static_cast<unsigned>(first >> 2) & 7};
                const bool is_frame = (first & 0x40) != 0;
                if (!is_frame) m.method &= 3;
                if (m.method < 3) m.index = index();
                (is_frame ? frames_ : targets_)[first & 3] = m;
                continue;
            }
            Fixup f;
            f.is_relative = (first & 0x40) == 0;
            f.offset = static_cast<std::uint32_t>(first & 3) << 8 | byte();
            switch ((first >> 2) & 15) {
            case 0: f.place = Fixup::Place::LowByte; break;
            case 5: f.is_for_the_loader = true; [[fallthrough]];
            case 1: f.place = Fixup::Place::Offset16; break;
            case 2: f.place = Fixup::Place::Selector; break;
            case 3: f.place = Fixup::Place::Far16; break;
            case 4: f.place = Fixup::Place::HighByte; break;
            case 9:
            case 13: f.place = Fixup::Place::Offset32; break;
            case 11: f.place = Fixup::Place::Far32; break;
            default: damaged("a fixup's kind");
            }
            target_of(f);
            add(f);
        }
    }
    void add(Fixup f) {
        ObjectSegment& s = module_.segments.at(data_segment_);
        const auto keep = [&](std::uint32_t at) {
            f.offset = at;
            f.number = fixup_count_++;
            if (static_cast<std::size_t>(at) + size_of(f.place) > s.bytes.size()) damaged("a fixup behind the end of its data");
            s.fixups.push_back(f);
        };
        if (copies_.empty()) return keep(data_at_ + f.offset);
        const std::uint32_t in_record = f.offset;
        for (const auto& [from, to] : copies_)
            if (from == in_record) keep(data_at_ + to);
    }

    void comment() {
        byte();
        const auto kind = static_cast<CommentKind>(byte());
        switch (kind) {
        case CommentKind::LibraryOld:
        case CommentKind::LibrarySearch: module_.libraries.emplace_back(as_text(record_.subspan(next_))); break;
        case CommentKind::DosOrder: module_.wants_dos_order = true; break;
        case CommentKind::LinkerWords: words(); break;
        case CommentKind::WeakExternal:
            while (!at_end()) {
                const std::size_t weak = place(index(), module_.externals.size());
                module_.externals[weak].otherwise = place(index(), module_.externals.size());
            }
            break;
        case CommentKind::DataInCode:
            if (byte() == 's') {
                const std::size_t segment = segment_place(index());
                const std::uint32_t from = offset();
                module_.segments[segment].data.emplace_back(from, offset());
            }
            break;
        default: break;
        }
    }
    void words() {
        const std::uint8_t kind = byte();
        if (kind == kImport) {
            const bool by_ordinal = byte() != 0;
            ImportedName i;
            i.name = name();
            i.module = name();
            if (by_ordinal) i.ordinal = static_cast<std::uint16_t>(number(2));
            else if (i.entry = name(); i.entry.empty()) i.entry = i.name;
            module_.imports.push_back(std::move(i));
        } else if (kind == kExport) {
            const std::uint8_t how = byte();
            ExportedName e;
            e.name = name();
            e.internal = name();
            if (e.internal.empty()) e.internal = e.name;
            if ((how & kByOrdinal) != 0) e.ordinal = static_cast<std::uint16_t>(number(2));
            e.is_resident = (how & kResident) != 0;
            e.has_no_data = (how & kNoData) != 0;
            e.parameter_words = how & kParameters;
            module_.exports.push_back(std::move(e));
        }
    }
    void end() {
        ended_ = true;
        for (const auto& [apart, base] : apart_in_)
            for (ObjectGroup& g : module_.groups)
                if (std::ranges::find(g.segments, base) != g.segments.end()) g.segments.push_back(apart);
        take_debug_parts();
        if ((byte() & 0x40) == 0) return;
        Fixup f;
        target_of(f);
        module_.start = StartAddress{f.target, f.displacement};
    }

    ByteView bytes_, record_;
    std::size_t next_ = 0;
    std::string source_;                    // the file that the lines are of
    bool has_begun_ = false;
    bool is_32_ = false, ended_ = false;
    ObjectModule module_;
    struct CommonType {
        std::optional<std::uint32_t> size;      // none: not one of a variable
        bool is_far = false;
    };
    std::vector<std::string> names_;
    std::vector<CommonType> types_;
    std::vector<std::size_t> segments_;     // the segments that have a number, by it
    std::vector<std::pair<std::size_t, std::size_t>> apart_in_;         // what stands apart, and the segment it goes into
    std::map<std::size_t, std::size_t> apart_by_name_;                  // by the number of its name: a module may have two of one name, one of them its own
    std::array<Method, 4> frames_{}, targets_{};
    std::size_t data_segment_ = 0;
    std::uint32_t data_at_ = 0;
    std::uint32_t fixup_count_ = 0;
    std::size_t repeated_from_ = 0;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> copies_;       // of repeated data: the place in the record, the place in the data
};

}  // namespace

std::size_t omf_size(ByteView bytes) {
    if (!is_omf(bytes)) return 0;
    for (std::size_t at = 0; at + 4 <= bytes.size();) {
        const bool is_last = (bytes[at] & 0xFE) == static_cast<std::uint8_t>(RecordKind::ModuleEnd);
        at += 3 + (bytes[at + 1] | static_cast<std::size_t>(bytes[at + 2]) << 8);
        if (is_last) return at <= bytes.size() ? at : 0;
    }
    return 0;
}
bool is_omf(ByteView file) { return file.size() > 4 && file[0] == static_cast<std::uint8_t>(RecordKind::ModuleBegin); }
ObjectModule read_omf(ByteView bytes, const std::string& file) { return Reader(bytes, file).run(); }

}  // namespace cb::build::linking
