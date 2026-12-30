#include "build/link/omf_reader.hpp"

#include <array>
#include <format>

#include "build/link/fault.hpp"

namespace cb::build::linking {
namespace {

// Kinds of records; the odd number after each is the same record with 32-bit offsets.
enum class RecordKind : std::uint8_t {
    ModuleBegin = 0x80, Comment = 0x88, ModuleEnd = 0x8A, Externals = 0x8C, Publics = 0x90, Lines = 0x94, Names = 0x96, Segment = 0x98, Group = 0x9A, Fixups = 0x9C,
    Data = 0xA0, RepeatedData = 0xA2, Commons = 0xB0, LocalExternals = 0xB4, LocalPublics = 0xB6, LocalNames = 0xCA,
};
enum class CommentKind : std::uint8_t { LibraryOld = 0x81, LibrarySearch = 0x9F, LinkerWords = 0xA0, WeakExternal = 0xA8, DataInCode = 0xFD };
constexpr std::uint8_t kImport = 1, kExport = 2;                                // of the linker's words
constexpr std::uint8_t kByOrdinal = 0x80, kResident = 0x40, kNoData = 0x20, kParameters = 0x1F;       // of an export
constexpr std::uint8_t kFarCommon = 0x61;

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
    // An index as records have it, from 1 on, for a list that begins at 0.
    std::size_t place(std::size_t index, std::size_t count) {
        if (index == 0 || index > count) damaged("a number of a list that is not there");
        return index - 1;
    }

    void one(RecordKind kind) {
        switch (kind) {
        case RecordKind::ModuleBegin: module_.name = name(); break;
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
                module_.externals.push_back({.name = name(), .is_local = kind == RecordKind::LocalExternals});
                index();                    // (its type)
            }
            break;
        case RecordKind::Commons: commons(); break;
        case RecordKind::Publics:
        case RecordKind::LocalPublics: publics(kind == RecordKind::LocalPublics); break;
        case RecordKind::Data: data(); break;
        case RecordKind::RepeatedData: repeated_data(); break;
        case RecordKind::Fixups: fixups(); break;
        case RecordKind::Lines: break;
        default: damaged(std::format("a record of the kind {:02X}h", static_cast<unsigned>(kind)));
        }
    }

    void segment() {
        constexpr std::array<std::uint32_t, 7> kAlignments = {1, 1, 2, 16, 256, 4, 4096};
        ObjectSegment s;
        const std::uint8_t how = byte();
        const unsigned alignment = how >> 5;
        if (alignment >= kAlignments.size()) damaged("a segment's alignment");
        s.alignment = kAlignments[alignment];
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
        module_.segments.push_back(std::move(s));
    }
    void group() {
        ObjectGroup g{.name = name_at(index()), .segments = {}};
        while (!at_end()) {
            if (byte() != 0xFF) damaged("a group of something else than segments");
            g.segments.push_back(place(index(), module_.segments.size()));
        }
        module_.groups.push_back(std::move(g));
    }
    void publics(bool is_local) {
        index();                            // (the group: the segment says it as well)
        const std::size_t segment = index();
        if (segment == 0) number(2);
        while (!at_end()) {
            PublicName p{.name = name(), .segment = std::nullopt, .offset = offset(), .is_local = is_local};
            if (segment != 0) p.segment = place(segment, module_.segments.size());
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

    ObjectSegment& data_segment() {
        const std::size_t at = place(index(), module_.segments.size());
        data_segment_ = at;
        data_at_ = offset();
        return module_.segments[at];
    }
    static void put(ObjectSegment& s, std::uint32_t at, ByteView bytes) {
        if (s.bytes.size() < at + bytes.size()) s.bytes.resize(at + bytes.size());
        std::ranges::copy(bytes, s.bytes.begin() + at);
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
        case 0: return {Reference::Kind::Segment, place(m.index, module_.segments.size())};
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
            case 1:
            case 5: f.place = Fixup::Place::Offset16; break;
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
            if (static_cast<std::size_t>(at) + size_of(f.place) > s.bytes.size()) damaged("a fixup behind the end of its data");
            s.fixups.push_back(f);
        };
        if (copies_.empty()) return keep(data_at_ + f.offset);
        for (const auto& [from, to] : copies_)
            if (from == f.offset) keep(data_at_ + to);
    }

    void comment() {
        byte();
        const auto kind = static_cast<CommentKind>(byte());
        switch (kind) {
        case CommentKind::LibraryOld:
        case CommentKind::LibrarySearch: module_.libraries.emplace_back(as_text(record_.subspan(next_))); break;
        case CommentKind::LinkerWords: words(); break;
        case CommentKind::WeakExternal:
            while (!at_end()) {
                const std::size_t weak = place(index(), module_.externals.size());
                module_.externals[weak].otherwise = place(index(), module_.externals.size());
            }
            break;
        case CommentKind::DataInCode:
            if (byte() == 's') {
                const std::size_t segment = place(index(), module_.segments.size());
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
        if ((byte() & 0x40) == 0) return;
        Fixup f;
        target_of(f);
        module_.start = StartAddress{f.target, f.displacement};
    }

    ByteView bytes_, record_;
    std::size_t next_ = 0;
    bool is_32_ = false, ended_ = false;
    ObjectModule module_;
    std::vector<std::string> names_;
    std::array<Method, 4> frames_{}, targets_{};
    std::size_t data_segment_ = 0;
    std::uint32_t data_at_ = 0;
    std::size_t repeated_from_ = 0;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> copies_;       // of repeated data: the place in the record, the place in the data
};

}  // namespace

bool is_omf(ByteView file) { return file.size() > 4 && file[0] == static_cast<std::uint8_t>(RecordKind::ModuleBegin); }
ObjectModule read_omf(ByteView bytes, const std::string& file) { return Reader(bytes, file).run(); }

}  // namespace cb::build::linking
