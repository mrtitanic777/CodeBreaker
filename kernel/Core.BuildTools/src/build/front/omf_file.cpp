// The object file of 16-bit code: the records Intel and Microsoft call OMF.
#include <algorithm>
#include <cctype>
#include <map>
#include <stdexcept>
#include <string_view>

#include "build/front/object_file.hpp"

namespace cb::build::front {
namespace {

enum class RecordType : std::uint8_t {
    Header = 0x80, Comment = 0x88, End = 0x8A, Externals = 0x8C, Publics = 0x90, Lines = 0x94, Names = 0x96, Segment = 0x98, Group = 0x9A, Fixups = 0x9C, Data = 0xA0, Commons = 0xB0,
};

// The classes of a comment.
constexpr std::uint8_t kTranslator = 0x00, kLibrary = 0x9F, kExtension = 0xA0, kPassEnd = 0xA2, kUser = 0xDF;
constexpr std::uint8_t kExport = 0x02;      // of kExtension

constexpr std::size_t kMostData = 1000;     // of a record; the linkers of the time read 1024 bytes at once

class Record {
public:
    explicit Record(RecordType type) : type_(type) {}

    Record& byte(unsigned v) {
        bytes_.push_back(static_cast<std::uint8_t>(v));
        return *this;
    }
    Record& word(unsigned v) { return byte(v & 0xFF).byte(v >> 8 & 0xFF); }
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
        Record(RecordType::Comment).byte(0).byte(kPassEnd).byte(1).write(out_);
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
        for (const ObjectFile::Section& s : file_.sections) {
            name_number(s.name);
            name_number(s.class_name);
        }
        Record r(RecordType::Names);
        for (const std::string& s : in_order_) {
            if (r.length() + s.size() > kMostData) {
                r.write(out_);
                r = Record(RecordType::Names);
            }
            r.name(s);
        }
        r.write(out_);
    }

    void segments() {
        for (const ObjectFile::Section& s : file_.sections) {
            const std::uint32_t size = s.size();
            if (size > 0x10000) throw std::length_error("segment '" + s.name + "' has more than 64K");
            const unsigned alignment = s.alignment >= 256 ? 4 : s.alignment >= 16 ? 3 : s.alignment >= 4 ? 5 : s.alignment >= 2 ? 2 : 1;
            constexpr unsigned kPublic = 2;     // parts of one name from several modules follow each other
            Record(RecordType::Segment).byte(alignment << 5 | kPublic << 2 | (size == 0x10000 ? 2 : 0)).word(size & 0xFFFF).index(name_number(s.name)).index(name_number(s.class_name)).index(1).write(out_);
        }
        Record group(RecordType::Group);
        group.index(name_number("DGROUP"));
        // (as Microsoft C has them: the constants first, then what has no value, then the data)
        using Kind = ObjectFile::Section::Kind;
        for (const Kind kind : {Kind::Constants, Kind::Zero, Kind::Data})
            for (std::size_t i = 0; i < file_.sections.size(); ++i)
                if (file_.sections[i].in_group && file_.sections[i].kind == kind) group.byte(0xFF).index(static_cast<unsigned>(i) + 1);
        group.write(out_);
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
    }

    void publics() {
        for (const ObjectFile::Symbol& s : file_.symbols) {
            if (s.kind != ObjectFile::Symbol::Kind::Defined || s.is_local) continue;
            const ObjectFile::Section& in = file_.sections[static_cast<std::size_t>(s.section)];
            Record(RecordType::Publics).index(in.in_group ? 1 : 0).index(static_cast<unsigned>(s.section) + 1).name(s.name).word(s.offset).index(0).write(out_);
        }
    }

    static std::uint32_t width(ObjectFile::Reference::Kind kind) { return kind == ObjectFile::Reference::Kind::FarPointer ? 4 : 2; }

    void data(int number) {
        const ObjectFile::Section& s = file_.sections[static_cast<std::size_t>(number)];
        if (s.kind == ObjectFile::Section::Kind::Zero) return;
        std::vector<ObjectFile::Reference> references = s.references;
        std::ranges::sort(references, {}, &ObjectFile::Reference::at);
        std::vector<std::uint8_t> bytes = s.bytes;
        // What is in a segment of this file is named by the segment; the offset in it stands in the bytes.
        for (const ObjectFile::Reference& r : references) {
            if (r.symbol < 0 || r.kind == ObjectFile::Reference::Kind::Segment) continue;
            const ObjectFile::Symbol& to = file_.symbols[static_cast<std::size_t>(r.symbol)];
            if (to.kind != ObjectFile::Symbol::Kind::Defined) continue;
            const std::uint32_t sum = (bytes[r.at] | static_cast<std::uint32_t>(bytes[r.at + 1]) << 8) + to.offset;
            bytes[r.at] = static_cast<std::uint8_t>(sum & 0xFF);
            bytes[r.at + 1] = static_cast<std::uint8_t>(sum >> 8 & 0xFF);
        }
        std::size_t next = 0;
        for (std::uint32_t at = 0; at < bytes.size();) {
            std::uint32_t end = static_cast<std::uint32_t>(std::min(bytes.size(), at + kMostData));
            // (no place is divided)
            for (std::size_t i = next; i < references.size() && references[i].at < end; ++i)
                if (references[i].at + width(references[i].kind) > end) end = references[i].at;
            Record r(RecordType::Data);
            r.index(static_cast<unsigned>(number) + 1).word(at);
            for (std::uint32_t i = at; i < end; ++i) r.byte(bytes[i]);
            r.write(out_);
            Record fixups(RecordType::Fixups);
            for (; next < references.size() && references[next].at < end; ++next) {
                if (fixups.length() + 8 > kMostData) {
                    fixups.write(out_);
                    fixups = Record(RecordType::Fixups);
                }
                fixup(fixups, references[next], references[next].at - at);
            }
            if (fixups.length() != 0) fixups.write(out_);
            at = end;
        }
        lines(number, s);
    }

    void fixup(Record& out, const ObjectFile::Reference& r, std::uint32_t at) const {
        using Kind = ObjectFile::Reference::Kind;
        unsigned place = 0;
        switch (r.kind) {
        case Kind::Offset16: case Kind::Relative16: place = 1; break;
        case Kind::Segment: place = 2; break;
        case Kind::FarPointer: place = 3; break;
        default: throw std::logic_error("a place of 32 bits in an object file of 16");
        }
        out.byte(0x80 | (r.kind != Kind::Relative16 ? 0x40 : 0) | place << 2 | at >> 8).byte(at & 0xFF);
        constexpr unsigned kOfTarget = 5, kNoDisplacement = 4;
        enum : unsigned { kSegment, kGroup, kExternal };
        if (r.symbol >= 0 && file_.symbols[static_cast<std::size_t>(r.symbol)].kind != ObjectFile::Symbol::Kind::Defined) {
            out.byte(kOfTarget << 4 | kNoDisplacement | kExternal).index(external_[static_cast<std::size_t>(r.symbol)]);
            return;
        }
        const int section = r.symbol >= 0 ? file_.symbols[static_cast<std::size_t>(r.symbol)].section : r.section;
        if (section < 0) out.byte(kGroup << 4 | kNoDisplacement | kGroup).index(1).index(1);
        else if (file_.sections[static_cast<std::size_t>(section)].in_group) out.byte(kGroup << 4 | kNoDisplacement | kSegment).index(1).index(static_cast<unsigned>(section) + 1);
        else out.byte(kOfTarget << 4 | kNoDisplacement | kSegment).index(static_cast<unsigned>(section) + 1);
    }

    void lines(int number, const ObjectFile::Section& s) {
        for (std::size_t at = 0; at < s.lines.size();) {
            Record r(RecordType::Lines);
            r.index(0).index(static_cast<unsigned>(number) + 1);
            for (; at < s.lines.size() && r.length() < kMostData; ++at) r.word(s.lines[at].line).word(s.lines[at].at);
            r.write(out_);
        }
    }

    const ObjectFile& file_;
    std::vector<std::uint8_t> out_;
    std::map<std::string, unsigned> names_;
    std::vector<std::string> in_order_;
    std::vector<unsigned> external_;        // the number of each symbol that is not in this file
};

}  // namespace

std::vector<std::uint8_t> ObjectFile::as_omf() const { return Omf(*this).run(); }

}  // namespace cb::build::front
