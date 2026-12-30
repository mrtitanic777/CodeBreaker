// The object file of 32-bit code: COFF as Visual C++ writes it.
#include <algorithm>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "build/front/object_file.hpp"

namespace cb::build::front {
namespace {

constexpr std::uint32_t kHeader = 20, kSectionHeader = 40, kRelocation = 10, kLine = 6;

// The marks of a section.
constexpr std::uint32_t kNoPadding = 0x08, kCode = 0x20, kInitialized = 0x40, kUninitialized = 0x80, kInfo = 0x200, kRemove = 0x800, kComdat = 0x1000, kMoreRelocations = 0x01000000, kDiscardable = 0x02000000,
                        kExecute = 0x20000000, kRead = 0x40000000, kWrite = 0x80000000;

constexpr std::uint8_t kClassExternal = 2, kClassStatic = 3, kClassFunction = 101, kClassFile = 103, kClassWeak = 105;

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
    void set(std::size_t at, std::uint32_t v) {
        for (std::size_t i = 0; i < 4; ++i) bytes[at + i] = static_cast<std::uint8_t>(v >> 8 * i);
    }
    std::vector<std::uint8_t> bytes;
};

class Coff {
public:
    explicit Coff(const ObjectFile& file) : file_(file) {}

    std::vector<std::uint8_t> run() {
        const std::size_t n = file_.sections.size();
        find_lines();
        symbols();
        std::uint32_t at = kHeader + kSectionHeader * static_cast<std::uint32_t>(n);
        std::vector<std::uint32_t> data(n), relocations(n), lines(n);
        for (std::size_t i = 0; i < n; ++i) {
            const ObjectFile::Section& s = file_.sections[i];
            if (s.kind != ObjectFile::Section::Kind::Zero && !s.bytes.empty()) data[i] = at, at += s.size();
            if (!s.references.empty()) relocations[i] = at, at += kRelocation * relocation_count(s);
            if (!lines_[i].empty()) lines[i] = at, at += kLine * static_cast<std::uint32_t>(lines_[i].size());
        }
        for (const auto& [place, f] : line_places_) table_.set(place, lines[static_cast<std::size_t>(file_.symbols[static_cast<std::size_t>(f->symbol)].section)] + kLine * f->first);
        for (std::size_t i = 0; i < n; ++i)
            for (Line& l : lines_[i])
                if (l.line == 0) l.at = symbol_entry_[l.at];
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
            out_.word(static_cast<unsigned>(std::min<std::size_t>(lines_[i].size(), 0xFFFF)));
            out_.dword(marks(s));
        }
        for (std::size_t i = 0; i < n; ++i) {
            const ObjectFile::Section& s = file_.sections[i];
            if (s.kind != ObjectFile::Section::Kind::Zero) out_.bytes.insert(out_.bytes.end(), s.bytes.begin(), s.bytes.end());
            relocate(s);
            for (const Line& l : lines_[i]) {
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
        case Kind::Debug: m = kInitialized | kRead | kDiscardable | kNoPadding; break;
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
        source_file(file_.source);
        std::uint32_t file = 0;     // that the last line was of
        for (std::size_t i = 0; i < file_.sections.size(); ++i) {
            const ObjectFile::Section& s = file_.sections[i];
            section_entry_.push_back(entries_);
            entry(s.name, 0, static_cast<int>(i) + 1, 0, kClassStatic, 1);
            table_.dword(s.size());
            table_.word(static_cast<unsigned>(std::min<std::size_t>(s.references.size(), 0xFFFF)));
            table_.word(static_cast<unsigned>(std::min<std::size_t>(lines_[i].size(), 0xFFFF)));
            table_.dword(0);
            table_.word(static_cast<unsigned>(s.belongs_to + 1));
            constexpr unsigned kNoOther = 1, kAnyOfThem = 2, kWithAnother = 5;
            table_.byte(!s.is_common ? 0 : s.belongs_to >= 0 ? kWithAnother : s.is_alone ? kNoOther : kAnyOfThem);
            table_.byte(0);
            table_.word(0);
        }
        auto described = functions_.begin();
        std::vector<std::pair<std::size_t, int>> stand_ins;       // the places in the table that name one
        std::optional<std::size_t> next_function, next_begin;     // the places in the table where the last one that has lines names the next
        for (std::size_t i = 0; i < file_.symbols.size(); ++i) {
            const ObjectFile::Symbol& s = file_.symbols[i];
            constexpr unsigned kFunction = 0x20;
            const FunctionLines* f = described != functions_.end() && described->symbol == static_cast<int>(i) ? &*described++ : nullptr;
            if (f != nullptr && std::exchange(file, f->parts.front().line.file) != f->parts.front().line.file) source_file(file_.source_of(f->parts.front().line));
            symbol_entry_.push_back(entries_);
            using Kind = ObjectFile::Symbol::Kind;
            if (s.kind == Kind::External && s.stand_in >= 0) {
                entry(s.name, 0, 0, s.is_function ? kFunction : 0, kClassWeak, 1);
                stand_ins.emplace_back(table_.bytes.size(), s.stand_in);
                table_.dword(0);
                constexpr std::uint32_t kSearchLibraries = 2;
                table_.dword(kSearchLibraries);
                for (int filler = 0; filler < 10; ++filler) table_.byte(0);
                continue;
            }
            entry(s.name, s.kind == Kind::Common ? s.size : s.kind == Kind::Defined ? s.offset : 0, s.kind == Kind::Defined ? s.section + 1 : 0, s.is_function ? kFunction : 0,
                  s.is_local ? kClassStatic : kClassExternal, f != nullptr ? 1 : 0);
            if (f == nullptr) continue;
            // Behind the function's name: its size and where its lines are, then three names for its first line, the number of its lines and its end.
            if (next_function) table_.set(*next_function, symbol_entry_.back());
            table_.dword(entries_);
            table_.dword(f->end - s.offset);
            line_places_.emplace_back(table_.bytes.size(), f);
            table_.dword(0);
            next_function = table_.bytes.size();
            table_.dword(0);
            table_.word(0);
            if (next_begin) table_.set(*next_begin, entries_);
            const auto line_of = [&](std::uint32_t line) {
                table_.dword(0);
                table_.word(line);
                table_.word(0);
                table_.dword(0);
            };
            entry(".bf", s.offset, s.section + 1, 0, kClassFunction, 1);
            line_of(f->first_line);
            next_begin = table_.bytes.size();
            table_.dword(0);
            table_.word(0);
            for (const FunctionLines::Part& p : f->parts) {
                if (std::exchange(file, p.line.file) != p.line.file) source_file(file_.source_of(p.line));
                entry(".lf", p.count, s.section + 1, 0, kClassFunction, 0);
            }
            entry(".ef", f->end, s.section + 1, 0, kClassFunction, 1);
            line_of(f->last_line);
            table_.dword(0);
            table_.word(0);
        }
        for (const auto& [place, symbol] : stand_ins) table_.set(place, symbol_entry_.at(static_cast<std::size_t>(symbol)));
    }

    // Each names the place of the next.
    void source_file(const std::string& name) {
        constexpr int kDebugSection = -2;
        if (last_source_) table_.set(*last_source_, entries_);
        last_source_ = table_.bytes.size() + 8;     // (behind the name)
        const auto parts = static_cast<unsigned>((name.size() + 17) / 18);
        entry(".file", 0, kDebugSection, 0, kClassFile, parts);
        for (std::size_t i = 0; i < parts * std::size_t{18}; ++i) table_.byte(i < name.size() ? static_cast<unsigned char>(name[i]) : 0);
    }

    // The lines of a function: the first one has 0, and in the place of the offset the function itself; the others are counted from the first, those of
    // another file and those before it as well.
    struct Line {
        std::uint32_t at = 0;
        unsigned line = 0;
    };
    struct FunctionLines {
        int symbol = 0;
        std::uint32_t first = 0, count = 0;     // among its section's
        std::uint32_t end = 0;
        std::uint32_t first_line = 0, last_line = 0;
        struct Part {               // the lines of one file that follow each other
            ObjectFile::Line line;  // the first of them
            std::uint32_t count = 0;
        };
        std::vector<Part> parts;
    };
    void find_lines() {
        lines_.resize(file_.sections.size());
        for (std::size_t i = 0; i < file_.sections.size(); ++i) {
            const ObjectFile::Section& s = file_.sections[i];
            if (s.lines.empty()) continue;
            std::vector<int> functions;
            for (std::size_t n = 0; n < file_.symbols.size(); ++n)
                if (const ObjectFile::Symbol& f = file_.symbols[n]; f.kind == ObjectFile::Symbol::Kind::Defined && f.is_function && f.section == static_cast<int>(i)) functions.push_back(static_cast<int>(n));
            const auto offset = [&](int symbol) { return file_.symbols[static_cast<std::size_t>(symbol)].offset; };
            std::ranges::sort(functions, {}, offset);
            for (std::size_t n = 0; n < functions.size(); ++n) {
                FunctionLines f;
                f.symbol = functions[n];
                f.first = static_cast<std::uint32_t>(lines_[i].size());
                f.end = n + 1 < functions.size() ? offset(functions[n + 1]) : s.size();
                for (const ObjectFile::Line& l : s.lines) {
                    if (l.at < offset(f.symbol) || l.at >= f.end) continue;
                    if (f.count == 0) f.first_line = l.line;
                    f.last_line = l.line;
                    // (0 is a function's beginning: the same number in another file has one of its own)
                    constexpr std::uint32_t kSameNumber = 0x7FFF;
                    const bool is_same = f.count != 0 && l.line == f.first_line;
                    if (is_same && l.file == f.parts.front().line.file) continue;
                    if (f.parts.empty() || f.parts.back().line.file != l.file) f.parts.push_back({l, 0});
                    ++f.parts.back().count;
                    lines_[i].push_back(f.count == 0 ? Line{static_cast<std::uint32_t>(f.symbol), 0} : Line{l.at, is_same ? kSameNumber : (l.line - f.first_line) & 0xFFFF});
                    ++f.count;
                }
                if (f.count != 0) functions_.push_back(f);
            }
        }
        std::ranges::sort(functions_, {}, &FunctionLines::symbol);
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
            case Kind::Image32: type = 7; break;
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
    std::optional<std::size_t> last_source_;    // where the last .file names the next
    std::vector<std::uint32_t> section_entry_, symbol_entry_;
    std::vector<std::vector<Line>> lines_;                  // of each section
    std::vector<FunctionLines> functions_;                  // those with lines, in the order of the symbols
    std::vector<std::pair<std::size_t, const FunctionLines*>> line_places_;     // where the table names the place of their lines in the file
};

// The sections as Visual C++ orders them, since LINK puts those of a program in the order it meets them: directives, what the run-time library looks through,
// constants, data, data with names of its own (the last one first), then code and what is there once only, as the functions came.
ObjectFile in_usual_order(ObjectFile file) {
    using Section = ObjectFile::Section;
    const auto place = [&](int n) {
        const Section& s = file.sections[static_cast<std::size_t>(n)];
        const int last_first = -n, behind_all = std::numeric_limits<int>::max() / 2;
        if (s.kind == Section::Kind::Directives) return std::pair(0, n);
        if (s.is_common || s.belongs_to >= 0 || s.kind == Section::Kind::Code) return std::pair(6, s.turn != 0 ? s.turn : behind_all + n);
        if (s.kind == Section::Kind::Debug) return std::pair(7, n);
        if (s.kind == Section::Kind::Zero) return std::pair(5, n);
        if (!s.name.starts_with('.')) return std::pair(4, last_first);
        if (s.name.starts_with(".data")) return std::pair(3, n);
        return std::pair(s.name.starts_with(".rdata") ? 2 : 1, n);
    };
    std::vector<int> order(file.sections.size()), now(file.sections.size());
    std::iota(order.begin(), order.end(), 0);
    std::ranges::sort(order, {}, place);
    std::vector<Section> sections;
    for (const int n : order) {
        now[static_cast<std::size_t>(n)] = static_cast<int>(sections.size());
        sections.push_back(std::move(file.sections[static_cast<std::size_t>(n)]));
    }
    const auto follow = [&](int& section) {
        if (section >= 0) section = now[static_cast<std::size_t>(section)];
    };
    for (Section& s : sections) {
        follow(s.belongs_to);
        for (ObjectFile::Reference& r : s.references) follow(r.section);
    }
    for (ObjectFile::Symbol& s : file.symbols) follow(s.section);
    file.sections = std::move(sections);
    return file;
}

}  // namespace

std::vector<std::uint8_t> ObjectFile::as_coff() const {
    const ObjectFile file = in_usual_order(*this);
    return Coff(file).run();
}

}  // namespace cb::build::front
