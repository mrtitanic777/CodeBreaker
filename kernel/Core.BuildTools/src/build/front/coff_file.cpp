// The object file of 32-bit code: COFF as Visual C++ writes it.
#include <algorithm>
#include <map>
#include <stdexcept>
#include <string_view>

#include "build/front/object_file.hpp"

namespace cb::build::front {
namespace {

constexpr std::uint32_t kHeader = 20, kSectionHeader = 40, kRelocation = 10, kLine = 6;

// The marks of a section.
constexpr std::uint32_t kCode = 0x20, kInitialized = 0x40, kUninitialized = 0x80, kInfo = 0x200, kRemove = 0x800, kComdat = 0x1000, kMoreRelocations = 0x01000000, kDiscardable = 0x02000000,
                        kExecute = 0x20000000, kRead = 0x40000000, kWrite = 0x80000000;

constexpr std::uint8_t kClassExternal = 2, kClassStatic = 3, kClassFile = 103;

class Out {
public:
    void byte(unsigned v) { bytes.push_back(static_cast<std::uint8_t>(v)); }
    void word(unsigned v) {
        byte(v & 0xFF);
        byte(v >> 8 & 0xFF);
    }
    void dword(std::uint32_t v) {
        word(v & 0xFFFF);
        word(v >> 16);
    }
    // Eight bytes, zeros behind it.
    void short_name(std::string_view s) {
        for (std::size_t i = 0; i < 8; ++i) byte(i < s.size() ? static_cast<unsigned char>(s[i]) : 0);
    }
    std::vector<std::uint8_t> bytes;
};

class Coff {
public:
    explicit Coff(const ObjectFile& file) : file_(file) {}

    std::vector<std::uint8_t> run() {
        const std::size_t n = file_.sections.size();
        symbols();
        std::uint32_t at = kHeader + kSectionHeader * static_cast<std::uint32_t>(n);
        std::vector<std::uint32_t> data(n), relocations(n), lines(n);
        for (std::size_t i = 0; i < n; ++i) {
            const ObjectFile::Section& s = file_.sections[i];
            if (s.kind != ObjectFile::Section::Kind::Zero && !s.bytes.empty()) data[i] = at, at += s.size();
            if (!s.references.empty()) relocations[i] = at, at += kRelocation * relocation_count(s);
            if (!s.lines.empty()) lines[i] = at, at += kLine * static_cast<std::uint32_t>(s.lines.size());
        }
        constexpr unsigned kI386 = 0x14C;
        out_.word(kI386);
        out_.word(static_cast<unsigned>(n));
        out_.dword(0);                      // (no time: the same source gives the same file)
        out_.dword(at);
        out_.dword(entries_);
        out_.word(0);
        out_.word(0);
        for (std::size_t i = 0; i < n; ++i) {
            const ObjectFile::Section& s = file_.sections[i];
            section_name(s.name);
            out_.dword(0);
            out_.dword(0);
            out_.dword(s.size());
            out_.dword(data[i]);
            out_.dword(relocations[i]);
            out_.dword(lines[i]);
            out_.word(static_cast<unsigned>(std::min<std::size_t>(s.references.size(), 0xFFFF)));
            out_.word(static_cast<unsigned>(std::min<std::size_t>(s.lines.size(), 0xFFFF)));
            out_.dword(marks(s));
        }
        for (const ObjectFile::Section& s : file_.sections) {
            if (s.kind != ObjectFile::Section::Kind::Zero) out_.bytes.insert(out_.bytes.end(), s.bytes.begin(), s.bytes.end());
            relocate(s);
            for (const ObjectFile::Line& l : s.lines) {
                out_.dword(l.at);
                out_.word(l.line);
            }
        }
        out_.bytes.insert(out_.bytes.end(), table_.bytes.begin(), table_.bytes.end());
        out_.dword(static_cast<std::uint32_t>(texts_.size()) + 4);
        out_.bytes.insert(out_.bytes.end(), texts_.begin(), texts_.end());
        return std::move(out_.bytes);
    }

private:
    static std::uint32_t relocation_count(const ObjectFile::Section& s) { return static_cast<std::uint32_t>(s.references.size() + (s.references.size() >= 0xFFFF ? 1 : 0)); }

    static std::uint32_t marks(const ObjectFile::Section& s) {
        using Kind = ObjectFile::Section::Kind;
        std::uint32_t m = 0;
        switch (s.kind) {
        case Kind::Code: m = kCode | kExecute | kRead; break;
        case Kind::Data: m = kInitialized | kRead | kWrite; break;
        case Kind::Constants: m = kInitialized | kRead; break;
        case Kind::Zero: m = kUninitialized | kRead | kWrite; break;
        case Kind::Debug: m = kInitialized | kRead | kDiscardable; break;
        case Kind::Directives: return kInfo | kRemove | 0x00100000;
        }
        if (s.is_common) m |= kComdat;
        if (s.references.size() >= 0xFFFF) m |= kMoreRelocations;
        std::uint32_t power = 1;
        for (int a = s.alignment; a > 1; a /= 2) ++power;
        return m | power << 20;
    }

    std::uint32_t text_place(std::string_view s) {
        const auto at = static_cast<std::uint32_t>(texts_.size()) + 4;
        texts_.insert(texts_.end(), s.begin(), s.end());
        texts_.push_back(0);
        return at;
    }
    void section_name(std::string_view s) {
        if (s.size() <= 8) out_.short_name(s);
        else out_.short_name("/" + std::to_string(text_place(s)));
    }
    void entry(std::string_view name, std::uint32_t value, int section, unsigned type, std::uint8_t storage, unsigned more) {
        if (name.size() <= 8) {
            table_.short_name(name);
        } else {
            table_.dword(0);
            table_.dword(text_place(name));
        }
        table_.dword(value);
        table_.word(static_cast<unsigned>(section) & 0xFFFF);
        table_.word(type);
        table_.byte(storage);
        table_.byte(more);
        entries_ += 1 + more;
    }

    void symbols() {
        constexpr int kDebugSection = -2;
        const auto parts = static_cast<unsigned>((file_.source.size() + 17) / 18);
        entry(".file", 0, kDebugSection, 0, kClassFile, parts);
        for (std::size_t i = 0; i < parts * std::size_t{18}; ++i) table_.byte(i < file_.source.size() ? static_cast<unsigned char>(file_.source[i]) : 0);
        for (std::size_t i = 0; i < file_.sections.size(); ++i) {
            const ObjectFile::Section& s = file_.sections[i];
            section_entry_.push_back(entries_);
            entry(s.name, 0, static_cast<int>(i) + 1, 0, kClassStatic, 1);
            table_.dword(s.size());
            table_.word(static_cast<unsigned>(std::min<std::size_t>(s.references.size(), 0xFFFF)));
            table_.word(static_cast<unsigned>(std::min<std::size_t>(s.lines.size(), 0xFFFF)));
            table_.dword(0);
            table_.word(0);
            constexpr unsigned kAnyOfThem = 2;
            table_.byte(s.is_common ? kAnyOfThem : 0);
            table_.byte(0);
            table_.word(0);
        }
        for (const ObjectFile::Symbol& s : file_.symbols) {
            constexpr unsigned kFunction = 0x20;
            symbol_entry_.push_back(entries_);
            using Kind = ObjectFile::Symbol::Kind;
            entry(s.name, s.kind == Kind::Common ? s.size : s.kind == Kind::Defined ? s.offset : 0, s.kind == Kind::Defined ? s.section + 1 : 0, s.is_function ? kFunction : 0,
                  s.is_local ? kClassStatic : kClassExternal, 0);
        }
    }

    void relocate(const ObjectFile::Section& s) {
        std::vector<ObjectFile::Reference> references = s.references;
        std::ranges::sort(references, {}, &ObjectFile::Reference::at);
        if (references.size() >= 0xFFFF) {
            out_.dword(static_cast<std::uint32_t>(references.size()) + 1);
            out_.dword(0);
            out_.word(0);
        }
        for (const ObjectFile::Reference& r : references) {
            unsigned type = 0;
            using Kind = ObjectFile::Reference::Kind;
            switch (r.kind) {
            case Kind::Offset32: type = 6; break;
            case Kind::Relative32: type = 0x14; break;
            case Kind::SectionIndex: type = 10; break;
            case Kind::SectionOffset: type = 11; break;
            default: throw std::logic_error("a place of 16 bits in an object file of 32");
            }
            out_.dword(r.at);
            out_.dword(r.symbol >= 0 ? symbol_entry_[static_cast<std::size_t>(r.symbol)] : section_entry_.at(static_cast<std::size_t>(r.section)));
            out_.word(type);
        }
    }

    const ObjectFile& file_;
    Out out_, table_;
    std::vector<char> texts_;               // the names that are longer than eight letters
    std::uint32_t entries_ = 0;
    std::vector<std::uint32_t> section_entry_, symbol_entry_;
};

}  // namespace

std::vector<std::uint8_t> ObjectFile::as_coff() const { return Coff(*this).run(); }

}  // namespace cb::build::front
