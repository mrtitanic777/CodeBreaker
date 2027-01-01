// The object file of 16-bit code: the records Intel and Microsoft call OMF. Those of 32-bit code have offsets of 4 bytes and a type that is odd.
#include <algorithm>
#include <cctype>
#include <map>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "build/front/object_file.hpp"

namespace cb::build::front {
namespace {

enum class RecordType : std::uint8_t {
    Header = 0x80, Comment = 0x88, End = 0x8A, Externals = 0x8C, Publics = 0x90, Lines = 0x94, Names = 0x96, Segment = 0x98, Group = 0x9A, Fixups = 0x9C, Data = 0xA0, Commons = 0xB0,
    Segment32 = 0x99, Data32 = 0xA1, CommonExternals = 0xBC, CommonData = 0xC2, CommonLines = 0xC4, LocalNames = 0xCA,
};

// The classes of a comment.
constexpr std::uint8_t kTranslator = 0x00, kLibrary = 0x9F, kExtension = 0xA0, kDebugStyle = 0xA1, kPassEnd = 0xA2, kUser = 0xDF;
constexpr std::uint8_t kExport = 0x02;      // of kExtension

// The groups, by their numbers in a file.
constexpr unsigned kDataGroup = 1, kFlatGroup = 2;      // (the second in files of 32 bits only)

constexpr std::size_t kMostData = 1000;     // of a record; the linkers of the time read 1024 bytes at once

class Record {
public:
    explicit Record(RecordType type) : type_(type) {}

    Record& byte(unsigned v) {
        bytes_.push_back(static_cast<std::uint8_t>(v));
        return *this;
    }
    Record& word(unsigned v) { return byte(v & 0xFF).byte(v >> 8 & 0xFF); }
    // An offset or a size, in the records that have a form of 32 bits.
    Record& offset(std::uint32_t v, bool is_32) {
        word(v & 0xFFFF);
        return is_32 ? word(v >> 16) : *this;
    }
    // A number of a name, a segment and so on: one byte below 128, else two.
    Record& index(unsigned v) {
        if (v >= 0x80) byte(0x80 | v >> 8);
        return byte(v & 0xFF);
    }
    Record& name(std::string_view s) {
        s = s.substr(0, 255);
        byte(static_cast<unsigned>(s.size()));
        bytes_.insert(bytes_.end(), s.begin(), s.end());
        return *this;
    }
    // The size of a variable that has no value yet.
    Record& size(std::uint32_t v) {
        if (v < 0x80) return byte(v);
        const int bytes = v < 0x10000 ? 2 : v < 0x1000000 ? 3 : 4;
        byte(bytes == 2 ? 0x81 : bytes == 3 ? 0x84 : 0x88);
        for (int i = 0; i < bytes; ++i) byte(v >> 8 * i & 0xFF);
        return *this;
    }
    std::size_t length() const { return bytes_.size(); }

    void write(std::vector<std::uint8_t>& out) const {
        const std::size_t start = out.size(), n = bytes_.size() + 1;
        out.push_back(static_cast<std::uint8_t>(type_));
        out.push_back(static_cast<std::uint8_t>(n & 0xFF));
        out.push_back(static_cast<std::uint8_t>(n >> 8));
        out.insert(out.end(), bytes_.begin(), bytes_.end());
        unsigned sum = 0;
        for (std::size_t i = start; i < out.size(); ++i) sum += out[i];
        out.push_back(static_cast<std::uint8_t>(0x100 - (sum & 0xFF)));
    }

private:
    RecordType type_;
    std::vector<std::uint8_t> bytes_;
};

class Omf {
public:
    explicit Omf(const ObjectFile& file) : file_(file) {}

    std::vector<std::uint8_t> run() {
        Record(RecordType::Header).name(file_.source).write(out_);
        comment(kTranslator, "CodeBreaker C");
        if (std::ranges::any_of(file_.sections, is_debug)) comment(kDebugStyle, "\x01" "CV");
        for (const std::string& s : file_.libraries) comment(kLibrary, s);
        for (const std::string& s : file_.comments) comment(kUser, s);
        names();
        segments();
        externals();
        publics();
        for (const int s : file_.exports) {
            const ObjectFile::Symbol& symbol = file_.symbols[static_cast<std::size_t>(s)];
            Record(RecordType::Comment).byte(0).byte(kExtension).byte(kExport).byte(0).name(symbol.name).name("").write(out_);
        }
        // (a linker looks no further on its first way through: it has to see what is common then)
        if (std::ranges::none_of(file_.sections, &ObjectFile::Section::is_common)) Record(RecordType::Comment).byte(0).byte(kPassEnd).byte(1).write(out_);
        for (std::size_t s = 0; s < file_.sections.size(); ++s) data(static_cast<int>(s));
        Record(RecordType::End).byte(0).write(out_);
        return std::move(out_);
    }

private:
    void comment(std::uint8_t kind, std::string_view text) {
        Record r(RecordType::Comment);
        r.byte(0).byte(kind);
        for (const char c : text) r.byte(static_cast<unsigned char>(c));
        r.write(out_);
    }

    unsigned name_number(const std::string& s) {
        const auto [at, is_new] = names_.emplace(s, static_cast<unsigned>(names_.size()) + 1);
        if (is_new) in_order_.push_back(s);
        return at->second;
    }
    void names() {
        name_number("");
        name_number("DGROUP");
        if (file_.is_32) name_number("FLAT");
        for (const ObjectFile::Section& s : file_.sections) {
            name_number(s.name);
            name_number(s.class_name);
        }
        for (const ObjectFile::Symbol& s : file_.symbols)
            if (is_common(s) && !s.is_local) name_number(s.name);
        const std::size_t seen_by_all = in_order_.size();
        for (const ObjectFile::Symbol& s : file_.symbols)
            if (is_common(s) && s.is_local) name_number(s.name);
        const auto write = [&](RecordType type, std::size_t from, std::size_t to) {
            Record r(type);
            for (; from < to; ++from) {
                const std::string& s = in_order_[from];
                if (r.length() + s.size() > kMostData) {
                    r.write(out_);
                    r = Record(type);
                }
                r.name(s);
            }
            if (r.length() != 0) r.write(out_);
        };
        write(RecordType::Names, 0, seen_by_all);
        write(RecordType::LocalNames, seen_by_all, in_order_.size());
    }

    static bool is_debug(const ObjectFile::Section& s) { return s.kind == ObjectFile::Section::Kind::Debug; }
    RecordType wide(RecordType type) const { return static_cast<RecordType>(static_cast<unsigned>(type) | (file_.is_32 ? 1U : 0U)); }
    bool is_common(const ObjectFile::Symbol& s) const { return s.kind == ObjectFile::Symbol::Kind::Defined && file_.sections[static_cast<std::size_t>(s.section)].is_common; }

    void segments() {
        unsigned next = 0;
        std::vector<std::size_t> in_order;
        for (std::size_t i = 0; i < file_.sections.size(); ++i)
            if (!file_.sections[i].is_common) in_order.push_back(i);
        std::ranges::stable_sort(in_order, {}, [&](std::size_t i) { return file_.sections[i].place; });
        segment_.resize(file_.sections.size());
        for (const std::size_t i : in_order) segment_[i] = ++next;
        for (std::size_t i = 0; i < file_.sections.size(); ++i)
            if (file_.sections[i].is_common) segment_[i] = segment_.at(static_cast<std::size_t>(std::ranges::find(file_.sections, file_.sections[i].name, &ObjectFile::Section::name) - file_.sections.begin()));
        for (const std::size_t i : in_order) {
            const ObjectFile::Section& s = file_.sections[i];
            const std::uint32_t size = s.size();
            if (is_debug(s)) {
                // (each module's own, and with the size in 32 bits: there may be more than 64K)
                constexpr unsigned kAnywhere = 0x20, kHas32Bits = 1;
                Record(RecordType::Segment32).byte(kAnywhere | kHas32Bits).word(size & 0xFFFF).word(size >> 16).index(name_number(s.name)).index(name_number(s.class_name)).index(1).write(out_);
                continue;
            }
            if (size > 0x10000 && !file_.is_32) throw std::length_error("segment '" + s.name + "' has more than 64K");
            const unsigned alignment = s.alignment >= 256 ? 4 : s.alignment >= 16 ? 3 : s.alignment >= 4 ? 5 : s.alignment >= 2 ? 2 : 1;
            constexpr unsigned kPublic = 2;     // parts of one name from several modules follow each other
            const unsigned last_bits = file_.is_32 ? 1 : size == 0x10000 ? 2 : 0;       // (offsets of 32 bits; a size of 64K)
            Record(wide(RecordType::Segment)).byte(alignment << 5 | kPublic << 2 | last_bits).offset(size, file_.is_32).index(name_number(s.name)).index(name_number(s.class_name)).index(1).write(out_);
        }
        Record group(RecordType::Group);
        group.index(name_number("DGROUP"));
        // (as Microsoft C has them: the constants first, then what has no value, then the data)
        using Kind = ObjectFile::Section::Kind;
        for (const Kind kind : {Kind::Constants, Kind::Zero, Kind::Data})
            for (std::size_t i = 0; i < file_.sections.size(); ++i)
                if (file_.sections[i].in_group && !file_.sections[i].is_common && file_.sections[i].kind == kind) group.byte(0xFF).index(segment_[i]);
        group.write(out_);
        if (file_.is_32) Record(RecordType::Group).index(name_number("FLAT")).write(out_);
    }

    // The symbols that something in this file refers to, or that stand in for another.
    std::vector<bool> needed_symbols() const {
        std::vector<bool> out(file_.symbols.size());
        for (const ObjectFile::Section& s : file_.sections)
            for (const ObjectFile::Reference& r : s.references)
                if (r.symbol >= 0) out[static_cast<std::size_t>(r.symbol)] = true;
        for (const ObjectFile::Symbol& s : file_.symbols)
            if (s.kind == ObjectFile::Symbol::Kind::External && s.stand_in >= 0) out[static_cast<std::size_t>(s.stand_in)] = true;
        return out;
    }

    void externals() {
        external_.assign(file_.symbols.size(), 0);
        unsigned next = 1;
        Record r(RecordType::Externals);
        for (std::size_t i = 0; i < file_.symbols.size(); ++i) {
            const ObjectFile::Symbol& s = file_.symbols[i];
            if (s.kind != ObjectFile::Symbol::Kind::External) continue;
            if (r.length() + s.name.size() > kMostData) {
                r.write(out_);
                r = Record(RecordType::Externals);
            }
            r.name(s.name).index(0);
            external_[i] = next++;
        }
        if (r.length() != 0) r.write(out_);
        for (std::size_t i = 0; i < file_.symbols.size(); ++i) {
            const ObjectFile::Symbol& s = file_.symbols[i];
            if (s.kind != ObjectFile::Symbol::Kind::Common) continue;
            constexpr unsigned kFar = 0x61, kNear = 0x62;
            Record c(RecordType::Commons);
            c.name(s.name).index(0);
            if (s.is_far) c.byte(kFar).size(s.size / s.element).size(s.element);
            else c.byte(kNear).size(s.size);
            c.write(out_);
            external_[i] = next++;
        }
        // What the linker keeps once is reached through its name in this file too. In 16 bits only what is needed is named,
        // as Visual C++ 1.52c does it: LINK leaves out a function that nobody needs unless its own file names it here.
        const std::vector<bool> needed = needed_symbols();
        Record common(RecordType::CommonExternals);
        for (std::size_t i = 0; i < file_.symbols.size(); ++i) {
            if (!is_common(file_.symbols[i]) || (!file_.is_32 && !needed[i])) continue;
            if (common.length() + 4 > kMostData) {
                common.write(out_);
                common = Record(RecordType::CommonExternals);
            }
            common.index(name_number(file_.symbols[i].name)).index(0);
            external_[i] = next++;
        }
        if (common.length() != 0) common.write(out_);
        for (std::size_t i = 0; i < file_.symbols.size(); ++i) {
            const ObjectFile::Symbol& s = file_.symbols[i];
            if (s.kind != ObjectFile::Symbol::Kind::External || s.stand_in < 0) continue;
            constexpr std::uint8_t kWeak = 0xA8;
            Record(RecordType::Comment).byte(0).byte(kWeak).index(external_[i]).index(external_.at(static_cast<std::size_t>(s.stand_in))).write(out_);
        }
    }

    void publics() {
        for (const ObjectFile::Symbol& s : file_.symbols) {
            if (s.kind != ObjectFile::Symbol::Kind::Defined || s.is_local || is_common(s)) continue;
            const ObjectFile::Section& in = file_.sections[static_cast<std::size_t>(s.section)];
            Record(wide(RecordType::Publics)).index(in.in_group ? kDataGroup : file_.is_32 ? kFlatGroup : 0).index(segment_[static_cast<std::size_t>(s.section)]).name(s.name).offset(s.offset, file_.is_32).index(0).write(out_);
        }
    }

    // (whether the offset has: in a file of 32 bits that of a far pointer too)
    bool has_32_bits(ObjectFile::Reference::Kind kind) const {
        using Kind = ObjectFile::Reference::Kind;
        return kind == Kind::Offset32 || kind == Kind::Relative32 || (file_.is_32 && kind == Kind::FarPointer);
    }
    std::uint32_t width(ObjectFile::Reference::Kind kind) const {
        return (has_32_bits(kind) ? 4 : 2) + (kind == ObjectFile::Reference::Kind::FarPointer ? 2 : 0);
    }

    void data(int number) {
        const ObjectFile::Section& s = file_.sections[static_cast<std::size_t>(number)];
        if (s.kind == ObjectFile::Section::Kind::Zero) return;
        std::vector<ObjectFile::Reference> references = s.references;
        std::ranges::sort(references, {}, &ObjectFile::Reference::at);
        std::vector<std::uint8_t> bytes = s.bytes;
        // What is in a segment of this file is named by the segment; the offset in it stands in the bytes.
        // A common section is named by its name, which stands at its start in OMF: where the name belongs further in (a table of virtual functions behind
        // the address of its class's record), that distance stands in the bytes, too.
        for (const ObjectFile::Reference& r : references) {
            if (r.symbol < 0 || r.kind == ObjectFile::Reference::Kind::Segment) continue;
            const ObjectFile::Symbol& to = file_.symbols[static_cast<std::size_t>(r.symbol)];
            if (to.kind != ObjectFile::Symbol::Kind::Defined) continue;
            const std::uint32_t offset_bytes = has_32_bits(r.kind) ? 4 : 2;
            std::uint32_t sum = to.offset;
            for (std::uint32_t i = 0; i < offset_bytes; ++i) sum += static_cast<std::uint32_t>(bytes[r.at + i]) << 8 * i;
            for (std::uint32_t i = 0; i < offset_bytes; ++i) bytes[r.at + i] = static_cast<std::uint8_t>(sum >> 8 * i & 0xFF);
        }
        std::size_t next = 0;
        for (std::uint32_t at = 0; at < bytes.size();) {
            std::uint32_t end = static_cast<std::uint32_t>(std::min(bytes.size(), at + kMostData));
            // (no place is divided; two may stand one byte apart, so all are looked at again when the end moves)
            for (std::size_t i = next; i < references.size() && references[i].at < end;) {
                const bool is_divided = references[i].at + width(references[i].kind) > end;
                if (is_divided) end = references[i].at;
                i = is_divided ? next : i + 1;
            }
            // (debug information has offsets of 32 bits in files of 16 bits too)
            const bool is_wide = is_debug(s) || file_.is_32;
            Record r(s.is_common ? wide(RecordType::CommonData) : is_wide ? RecordType::Data32 : RecordType::Data);
            if (s.is_common) common_start(r, number, at);
            else r.index(segment_[static_cast<std::size_t>(number)]).offset(at, is_wide);
            for (std::uint32_t i = at; i < end; ++i) r.byte(bytes[i]);
            r.write(out_);
            Record fixups(wide(RecordType::Fixups));
            for (; next < references.size() && references[next].at < end; ++next) {
                if (fixups.length() + 8 > kMostData) {
                    fixups.write(out_);
                    fixups = Record(wide(RecordType::Fixups));
                }
                fixup(fixups, references[next], references[next].at - at);
            }
            if (fixups.length() != 0) fixups.write(out_);
            at = end;
        }
        lines(number, s);
    }

    // The one name a section that is common has.
    const ObjectFile::Symbol& name_in(int section) const {
        for (const ObjectFile::Symbol& s : file_.symbols)
            if (s.kind == ObjectFile::Symbol::Kind::Defined && s.section == section) return s;
        throw std::logic_error("a common section without a name");
    }

    void common_start(Record& r, int number, std::uint32_t at) {
        const ObjectFile::Section& s = file_.sections[static_cast<std::size_t>(number)];
        const ObjectFile::Symbol& name = name_in(number);
        constexpr unsigned kGoesOn = 1, kLocal = 4, kNoOther = 0, kAnyOfThem = 0x10, kFarCode = 1, kInSegment = 0;
        const bool is_far = name.is_far && s.kind == ObjectFile::Section::Kind::Code;
        r.byte((at == 0 ? 0 : kGoesOn) | (name.is_local ? kLocal : 0)).byte((s.is_alone ? kNoOther : kAnyOfThem) | (is_far ? kFarCode : kInSegment)).byte(is_far ? 2 : 0).offset(at, file_.is_32).index(0);
        if (!is_far) r.index(s.in_group ? kDataGroup : file_.is_32 ? kFlatGroup : 0).index(segment_[static_cast<std::size_t>(number)]);
        r.index(name_number(name.name));
    }

    void fixup(Record& out, const ObjectFile::Reference& r, std::uint32_t at) const {
        using Kind = ObjectFile::Reference::Kind;
        unsigned place = 0;
        switch (r.kind) {
        case Kind::Offset16: place = r.is_of_far_function ? 5 : 1; break;      // (5: "loader resolved")
        case Kind::Relative16: place = 1; break;
        case Kind::Segment: place = 2; break;
        case Kind::FarPointer: place = file_.is_32 ? 11 : 3; break;
        case Kind::Offset32: case Kind::Relative32:
            if (!file_.is_32) throw std::logic_error("a place of 32 bits in an object file of 16");
            place = 9;
            break;
        default: throw std::logic_error("a place that OMF does not have");
        }
        out.byte(0x80 | (r.kind != Kind::Relative16 && r.kind != Kind::Relative32 ? 0x40 : 0) | place << 2 | at >> 8).byte(at & 0xFF);
        constexpr unsigned kOfTarget = 5, kNoDisplacement = 4;
        enum : unsigned { kSegment, kGroup, kExternal };
        if (file_.is_32) {
            const unsigned by_name = r.symbol >= 0 ? external_[static_cast<std::size_t>(r.symbol)] : 0;
            const int in = r.symbol >= 0 ? file_.symbols[static_cast<std::size_t>(r.symbol)].section : r.section;
            const unsigned to = by_name != 0 ? kExternal : kSegment;
            // (debug information names the segment itself: the linker makes the section's number of it)
            if (r.kind == Kind::FarPointer || r.kind == Kind::Segment) out.byte(kOfTarget << 4 | kNoDisplacement | to);
            else out.byte(kGroup << 4 | kNoDisplacement | to).index(kFlatGroup);
            out.index(by_name != 0 ? by_name : segment_.at(static_cast<std::size_t>(in)));
            return;
        }
        if (r.symbol >= 0 && external_[static_cast<std::size_t>(r.symbol)] != 0) {
            out.byte(kOfTarget << 4 | kNoDisplacement | kExternal).index(external_[static_cast<std::size_t>(r.symbol)]);
            return;
        }
        const int section = r.symbol >= 0 ? file_.symbols[static_cast<std::size_t>(r.symbol)].section : r.section;
        if (section < 0) out.byte(kGroup << 4 | kNoDisplacement | kGroup).index(1).index(1);
        else if (file_.sections[static_cast<std::size_t>(section)].in_group) out.byte(kGroup << 4 | kNoDisplacement | kSegment).index(1).index(segment_[static_cast<std::size_t>(section)]);
        else out.byte(kOfTarget << 4 | kNoDisplacement | kSegment).index(segment_[static_cast<std::size_t>(section)]);
    }

    void lines(int number, const ObjectFile::Section& s) {
        for (std::size_t at = 0; at < s.lines.size();) {
            const std::uint32_t file = s.lines[at].file;
            if (std::exchange(last_file_, file) != file) Record(RecordType::Header).name(file_.source_of(s.lines[at])).write(out_);
            Record r(wide(s.is_common ? RecordType::CommonLines : RecordType::Lines));
            if (s.is_common) r.byte(at == 0 ? 0 : 1).index(name_number(name_in(number).name));
            else r.index(0).index(segment_[static_cast<std::size_t>(number)]);
            for (; at < s.lines.size() && s.lines[at].file == file && r.length() < kMostData; ++at) r.word(s.lines[at].line).offset(s.lines[at].at, file_.is_32);
            r.write(out_);
        }
    }

    const ObjectFile& file_;
    std::uint32_t last_file_ = 0;           // the one that the lines written last are of
    std::vector<std::uint8_t> out_;
    std::map<std::string, unsigned> names_;
    std::vector<std::string> in_order_;
    std::vector<unsigned> segment_;         // the number of each section's segment
    std::vector<unsigned> external_;        // the number of each symbol the linker finds by its name; 0: it is in a segment of this file
};

}  // namespace

std::vector<std::uint8_t> ObjectFile::as_omf() const { return Omf(*this).run(); }

}  // namespace cb::build::front
