#include "build/link/coff_reader.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "build/link/fault.hpp"
#include "build/link/output.hpp"

namespace cb::build::linking {
namespace {

constexpr std::uint32_t kI386 = 0x14C;
constexpr std::size_t kHeaderSize = 20, kSectionSize = 40, kSymbolSize = 18, kRelocationSize = 10;

namespace storage {
constexpr std::uint8_t kExternal = 2, kStatic = 3, kFunction = 101, kFile = 103, kSection = 104, kWeak = 105;
}
namespace section_number {
constexpr int kUndefined = 0, kAbsolute = -1;
}
namespace relocation {
constexpr std::uint32_t kAbsolute = 0, kDir16 = 1, kRel16 = 2, kDir32 = 6, kDir32NoBase = 7, kSectionNumber = 0xA, kSection32 = 0xB, kRel32 = 0x14;
}
// What a weak external's record says: which names are looked for in the libraries before the other one is taken.
constexpr std::uint32_t kNotInLibraries = 1, kAlias = 3;
// Of a symbol: it is a function.
constexpr std::uint32_t kIsFunction = 0x20;

std::string lower(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

class Reader {
public:
    Reader(ByteView file, const std::string& name) : file_(file) { module_.file = module_.name = name; }

    ObjectModule run() {
        section_count_ = number(2, 2);
        symbols_ = number(8, 4);
        symbol_count_ = number(12, 4);
        texts_ = symbols_ + symbol_count_ * kSymbolSize;
        if (symbol_count_ > file_.size() / kSymbolSize || texts_ > file_.size()) damaged();
        const std::size_t sections = kHeaderSize + number(16, 2);
        for (std::size_t i = 0; i < section_count_; ++i) read_section(sections + i * kSectionSize);
        read_symbols();
        for (std::size_t i = 0; i < section_count_; ++i)
            if (place_of_[i]) read_relocations(sections + i * kSectionSize, module_.segments[*place_of_[i]]);
        for (const auto& [section, part] : debug_sections_) read_debug_places(sections + section * kSectionSize, module_.debug_parts[part]);
        read_lines(sections);
        return std::move(module_);
    }

private:
    [[noreturn]] void damaged() const { throw Fault(fault::kBadObject, module_.file + " is damaged"); }
    std::uint32_t number(std::size_t at, int size) const {
        if (at + static_cast<std::size_t>(size) > file_.size()) damaged();
        return number_at(file_, at, size);
    }
    std::string text(std::size_t at, std::size_t most) const {
        const std::size_t end = std::min(file_.size(), most > file_.size() - at ? file_.size() : at + most);
        std::string out;
        for (; at < end && file_[at] != 0; ++at) out += static_cast<char>(file_[at]);
        return out;
    }
    std::string text_behind(std::uint32_t offset) const {
        if (texts_ + offset >= file_.size()) damaged();
        return text(texts_ + offset, file_.size());
    }

    void read_section(std::size_t at) {
        using namespace section_flags;
        constexpr std::size_t kName = 8;
        number(at, 4);
        std::string name = text(at, kName);
        if (name.starts_with('/')) {
            std::uint32_t offset = 0;
            std::from_chars(name.data() + 1, name.data() + name.size(), offset);
            name = text_behind(offset);
        }
        const std::uint32_t size = number(at + 16, 4), begin = number(at + 20, 4), flags = number(at + 36, 4);
        const bool has_bytes = begin != 0 && (flags & kNoData) == 0;
        if (has_bytes && (begin > file_.size() || size > file_.size() - begin)) damaged();
        if ((flags & kForLinker) != 0) {
            if (name == ".drectve" && has_bytes) read_words_for_linker(as_text(file_.subspan(begin, size)), module_);
            place_of_.emplace_back();
            return;
        }
        if ((flags & kLeftOut) != 0 || name.starts_with(".debug")) {
            if (const auto kind = debug_kind(name)) {
                debug_sections_.emplace(place_of_.size(), module_.debug_parts.size());
                module_.debug_parts.push_back({.kind = *kind, .bytes = Bytes(file_.begin() + begin, file_.begin() + begin + (has_bytes ? size : 0)), .places = {}, .with = {}});
            }
            place_of_.emplace_back();
            return;
        }
        constexpr std::uint32_t kAlignment = 20, kUsual = 16;
        const std::uint32_t alignment = (flags & kNoPadding) != 0 ? 1 : flags >> kAlignment & 0xF;
        ObjectSegment s{.name = std::move(name), .class_name = (flags & kCode) != 0 ? "CODE" : (flags & kNoData) != 0 ? "BSS" : "DATA", .alignment = alignment == 0 ? kUsual : 1u << (alignment - 1), .is_32 = true, .size = size};
        s.section_flags = flags & (kCode | kData | kNoData | kDiscardable | kNotCached | kStays | kShared | kExecutable | kReadable | kWritable);
        if (has_bytes) s.bytes.assign(file_.begin() + begin, file_.begin() + begin + size);
        if ((flags & kApart) != 0) s.apart = Apart{.name = {}, .choice = Apart::Choice::Any};
        place_of_.emplace_back(module_.segments.size());
        module_.segments.push_back(std::move(s));
    }

    static std::optional<DebugPart::Kind> debug_kind(const std::string& section) {
        if (section == ".debug$S") return DebugPart::Kind::Symbols;
        if (section == ".debug$T") return DebugPart::Kind::Types;
        if (section == ".debug$P") return DebugPart::Kind::PrecompiledTypes;
        if (section == ".debug$F") return DebugPart::Kind::Frames;
        return std::nullopt;
    }

    struct SymbolRecord {
        std::string name;
        std::uint32_t value = 0, type = 0;
        int section = 0;                    // from 1 on, or one of section_number
        std::uint8_t storage = 0, more = 0; // so many records more belong to it
    };
    SymbolRecord symbol(std::size_t i) const {
        const std::size_t at = symbols_ + i * kSymbolSize;
        SymbolRecord s;
        s.name = number(at, 4) == 0 ? text_behind(number(at + 4, 4)) : text(at, 8);
        s.value = number(at + 8, 4);
        s.section = static_cast<std::int16_t>(number(at + 12, 2));
        s.type = number(at + 14, 2);
        s.storage = file_[at + 16];
        s.more = file_[at + 17];
        return s;
    }
    static bool is_for_others(const SymbolRecord& s) { return s.storage == storage::kExternal || s.storage == storage::kWeak; }
    // Its segment here; none: there is none, or it does not go into the program.
    std::optional<std::size_t> segment_of(const SymbolRecord& s) const {
        if (s.section <= 0) return std::nullopt;
        if (static_cast<std::size_t>(s.section) > place_of_.size()) damaged();
        return place_of_[static_cast<std::size_t>(s.section) - 1];
    }

    void read_symbols() {
        std::vector<bool> is_named(module_.segments.size());            // (of a section that stands apart: its own record was there)
        for (std::size_t i = 0; i < symbol_count_; ++i) {
            const SymbolRecord s = symbol(i);
            const std::size_t record = i;
            i += s.more;
            const auto segment = segment_of(s);
            if (const auto part = s.section > 0 ? debug_sections_.find(static_cast<std::size_t>(s.section) - 1) : debug_sections_.end(); part != debug_sections_.end() && s.more != 0) read_debug_choice(symbols_ + (record + 1) * kSymbolSize, module_.debug_parts[part->second]);
            if (segment && module_.segments[*segment].apart) {
                Apart& apart = *module_.segments[*segment].apart;
                if (!is_named[*segment]) {
                    is_named[*segment] = true;
                    if (s.more != 0) read_choice(symbols_ + (record + 1) * kSymbolSize, apart);
                } else if (apart.name.empty()) {
                    apart.name = s.name;
                    apart.is_local = !is_for_others(s);
                }
            }
            if (!is_for_others(s)) continue;
            if (s.section > 0) {
                if (segment) module_.publics.push_back({s.name, segment, s.value});
            } else if (s.section == section_number::kAbsolute) {
                module_.publics.push_back({s.name, std::nullopt, s.value});
            } else if (s.section == section_number::kUndefined) {
                external(record);
            }
        }
    }
    void read_choice(std::size_t at, Apart& apart) const {
        using Choice = Apart::Choice;
        constexpr Choice kAll[] = {Choice::Any, Choice::Only, Choice::Any, Choice::SameSize, Choice::SameBytes, Choice::With, Choice::Largest};
        const std::uint32_t choice = number(at + 14, 1), with = number(at + 12, 2);
        if (choice < std::size(kAll)) apart.choice = kAll[choice];
        if (apart.choice != Choice::With) return;
        if (with == 0 || with > place_of_.size() || !place_of_[with - 1]) damaged();
        apart.with = *place_of_[with - 1];
    }
    void read_debug_choice(std::size_t at, DebugPart& part) const {
        constexpr std::uint32_t kWith = 5;
        const std::uint32_t with = number(at + 12, 2);
        if (number(at + 14, 1) != kWith) return;
        if (with == 0 || with > place_of_.size()) damaged();
        part.with = place_of_[with - 1];
    }
    // The number that the symbol has among the externals.
    std::size_t external(std::size_t record) {
        if (const auto at = externals_.find(record); at != externals_.end()) return at->second;
        const SymbolRecord s = symbol(record);
        const std::size_t mine = module_.externals.size();
        externals_.emplace(record, mine);
        ExternalName e{.name = s.name, .is_section = s.storage == storage::kSection};
        if (s.section == section_number::kUndefined && s.storage == storage::kExternal && s.value != 0) e.common_size = s.value;
        module_.externals.push_back(std::move(e));
        if (s.storage == storage::kWeak && s.section == section_number::kUndefined && s.more != 0) {
            const std::size_t more = symbols_ + (record + 1) * kSymbolSize, other = number(more, 4);
            if (other >= symbol_count_ || other == record) damaged();
            if (number(more + 4, 4) == kAlias) {        // (another name for all modules, as OLDNAMES.LIB gives them)
                module_.aliases.push_back({s.name, symbol(other).name});
                return mine;
            }
            const std::size_t stand_in = external(other);
            module_.externals[mine].otherwise = stand_in;
            module_.externals[mine].is_in_libraries = number(more + 4, 4) != kNotInLibraries;
        }
        return mine;
    }

    // Where the records of a section are, and how many.
    std::pair<std::size_t, std::size_t> relocations(std::size_t section) const {
        std::size_t begin = number(section + 24, 4);
        std::size_t count = number(section + 32, 2);
        if (count == 0xFFFF && (number(section + 36, 4) & section_flags::kManyRelocations) != 0) {          // (the first record says how many there are)
            count = number(begin, 4) - 1;
            begin += kRelocationSize;
        }
        if (begin > file_.size() || count > (file_.size() - begin) / kRelocationSize) damaged();
        return {begin, count};
    }
    void read_debug_places(std::size_t at, DebugPart& part) const {
        using What = DebugPart::Place::What;
        const std::uint32_t base = number(at + 12, 4);
        const auto [begin, count] = relocations(at);
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t r = begin + i * kRelocationSize;
            const std::uint32_t kind = number(r + 8, 2), record = number(r + 4, 4);
            if (kind == relocation::kAbsolute) continue;
            if (kind != relocation::kSection32 && kind != relocation::kSectionNumber && kind != relocation::kDir32NoBase) throw Fault(fault::kBadObject, std::format("{}: a relocation of the kind {:X}h is not known in what is for debuggers", module_.called(), kind));
            DebugPart::Place p{.what = kind == relocation::kSection32 ? What::Offset : kind == relocation::kSectionNumber ? What::Section : What::FromBase, .offset = number(r, 4) - base, .size = static_cast<std::uint8_t>(kind == relocation::kSectionNumber ? 2 : 4)};
            if (record >= symbol_count_ || part.bytes.size() < 4 || p.offset > part.bytes.size() - p.size) damaged();
            const SymbolRecord to = symbol(record);
            if (const auto segment = segment_of(to); segment && !is_for_others(to)) {
                p.segment = *segment;
                p.displacement = to.value;
            } else {
                p.symbol = to.name;
            }
            part.places.push_back(std::move(p));
        }
    }

    // The lines stand by section, each function's behind a record with the number 0 that names it. The symbols tell the rest: .file the source file from
    // there on, .bf the line where a function begins (the numbers count from there), .lf how many of the function's records follow in that file.
    void read_lines(std::size_t sections) {
        std::string file;
        for (std::size_t i = 0; i < symbol_count_; ++i) {
            const SymbolRecord s = symbol(i);
            const std::size_t more = symbols_ + (i + 1) * kSymbolSize;
            if (s.storage == storage::kFile && s.more != 0) file = text(more, s.more * kSymbolSize);
            else if (s.type == kIsFunction && (s.storage == storage::kExternal || s.storage == storage::kStatic) && s.more != 0 && segment_of(s) && number(more + 8, 4) != 0) i = read_function(i, s, sections + (static_cast<std::size_t>(s.section) - 1) * kSectionSize, file);
            i += symbol(i).more;
        }
    }
    // The last symbol that belongs to it.
    std::size_t read_function(std::size_t first, const SymbolRecord& function, std::size_t section, std::string& file) {
        constexpr std::size_t kLineSize = 6;
        constexpr std::uint32_t kSameLine = 0x7FFF;                     // (as that where the function begins; 0 has another meaning)
        const std::uint32_t size = number(symbols_ + (first + 1) * kSymbolSize + 4, 4), base = number(section + 12, 4);
        std::size_t at = number(symbols_ + (first + 1) * kSymbolSize + 8, 4);
        const std::size_t begin = number(section + 28, 4), end = begin + number(section + 34, 2) * kLineSize, segment = *segment_of(function);
        const std::uint32_t most = module_.segments[segment].size;
        if (at < begin || at >= end || end > file_.size() || function.value > most || size > most - function.value) return first;       // (they are not lines of it)
        std::uint32_t line = 0;
        std::vector<LineRun> runs;
        const auto take = [&](std::size_t count) {
            for (; count != 0 && at + kLineSize <= end; --count, at += kLineSize) {
                const std::uint32_t behind = number(at + 4, 2);
                if (behind == 0 && !runs.empty()) return;               // (the next function)
                if (behind != 0 && number(at, 4) - base > most) damaged();
                if (runs.empty() || runs.back().file != file) runs.push_back({.file = file, .segment = segment, .end = 0, .lines = {}});
                runs.back().lines.push_back({behind == 0 ? function.value : number(at, 4) - base, static_cast<std::uint16_t>(line + (behind == kSameLine ? 0 : behind))});
            }
        };
        std::size_t last = first, i = first + 1 + function.more;
        for (; i < symbol_count_; ++i) {
            const SymbolRecord s = symbol(i);
            if (s.storage == storage::kFile && s.more != 0) file = text(symbols_ + (i + 1) * kSymbolSize, s.more * kSymbolSize);
            else if (s.type == kIsFunction && s.section > 0) break;
            else if (s.storage != storage::kFunction) {                 // (a name that the function refers to may stand here)
                i += s.more;
                continue;
            } else if (s.name == ".bf" && s.more != 0) line = number(symbols_ + (i + 1) * kSymbolSize + 4, 2);
            else if (s.name == ".lf") take(s.value);
            last = i;
            i += s.more;
            if (s.name == ".ef") break;
        }
        take(end);                                                      // (what no .lf spoke of)
        for (std::size_t r = 0; r < runs.size(); ++r) {
            runs[r].end = r + 1 < runs.size() ? runs[r + 1].lines.front().offset : function.value + size;
            module_.line_runs.push_back(std::move(runs[r]));
        }
        return last;
    }

    void read_relocations(std::size_t at, ObjectSegment& s) {
        const std::uint32_t base = number(at + 12, 4);
        const auto [begin, count] = relocations(at);
        s.fixups.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t r = begin + i * kRelocationSize;
            const std::uint32_t kind = number(r + 8, 2), record = number(r + 4, 4);
            Fixup f{.offset = number(r, 4) - base};
            switch (kind) {
            case relocation::kAbsolute: continue;
            case relocation::kDir16: f.place = Fixup::Place::Offset16; break;
            case relocation::kRel16: f.place = Fixup::Place::Offset16, f.is_relative = true; break;
            case relocation::kDir32: f.place = Fixup::Place::Offset32; break;
            case relocation::kDir32NoBase: f.place = Fixup::Place::FromBase32; break;
            case relocation::kSection32: f.place = Fixup::Place::FromSection32; break;
            case relocation::kRel32: f.place = Fixup::Place::Offset32, f.is_relative = true; break;
            default: throw Fault(fault::kBadObject, std::format("{}: a relocation of the kind {:X}h is not known", module_.called(), kind));
            }
            if (record >= symbol_count_ || f.offset > s.size || size_of(f.place) > s.size - f.offset) damaged();
            const SymbolRecord to = symbol(record);
            if (is_for_others(to)) {
                f.target = {Reference::Kind::External, external(record)};
            } else if (const auto segment = segment_of(to)) {
                f.target = {Reference::Kind::Segment, *segment};
                f.displacement = to.value;
            } else if (to.storage == storage::kSection && to.section == section_number::kUndefined) {
                f.target = {Reference::Kind::External, external(record)};
            } else {
                throw Fault(fault::kBadObject, std::format("{}: a relocation refers to {}, which has no place", module_.called(), to.name));
            }
            if (s.bytes.size() < f.offset + size_of(f.place)) damaged();
            s.fixups.push_back(f);
        }
    }

    ByteView file_;
    ObjectModule module_;
    std::size_t section_count_ = 0, symbols_ = 0, symbol_count_ = 0, texts_ = 0;
    std::vector<std::optional<std::size_t>> place_of_;          // of each section: its number among the segments
    std::map<std::size_t, std::size_t> debug_sections_;         // section, and its number among the parts for debuggers
    std::map<std::size_t, std::size_t> externals_;              // by the number of the record
};

// NAME[=INTERNAL][,@ORDINAL[,NONAME]][,DATA][,CONSTANT][,PRIVATE]: `_name` is given to others as `name`, another decorated name as it is.
ExportedName read_export(std::string_view text) {
    ExportedName out;
    const std::size_t comma = std::min(text.find(','), text.size());
    std::string_view name = text.substr(0, comma), options = text.substr(comma);
    const std::size_t equals = name.find('=');
    out.internal = name.substr(equals == std::string_view::npos ? 0 : equals + 1);
    out.name = name.substr(0, equals);
    if (equals == std::string_view::npos && name.starts_with('_') && name.find('@') == std::string_view::npos) out.name.erase(0, 1);
    while (!options.empty()) {
        options.remove_prefix(1);
        const std::string_view said = options.substr(0, options.find(','));
        options.remove_prefix(said.size());
        const std::string word = lower(said);
        if (word.starts_with('@')) {
            std::uint16_t v = 0;
            std::from_chars(word.data() + 1, word.data() + word.size(), v);
            out.ordinal = v;
        } else if (word == "noname") {
            out.has_no_name = true;
        } else if (word == "data") {
            out.is_data = true;
        } else if (word == "constant") {
            out.is_constant = true;
        } else if (word == "private") {
            out.is_private = true;
        }
    }
    return out;
}

}  // namespace

bool is_coff(ByteView file) { return file.size() >= kHeaderSize && number_at(file, 0, 2) == kI386; }

bool is_coff_member(ByteView member) {
    constexpr std::uint32_t kNoMachine = 0, kShortImport = 0xFFFF;
    return is_coff(member) || (member.size() >= kHeaderSize && number_at(member, 0, 2) == kNoMachine && number_at(member, 2, 2) != kShortImport);
}

ObjectModule read_coff(ByteView file, const std::string& name) { return Reader(file, name).run(); }

void read_words_for_linker(std::string_view text, ObjectModule& module) {
    constexpr std::string_view kBlanks{" \t\r\n\0", 5};
    for (std::size_t at = 0;;) {
        at = text.find_first_not_of(kBlanks, at);
        if (at == std::string_view::npos) return;
        std::string word;
        for (bool is_in_marks = false; at < text.size() && (is_in_marks || kBlanks.find(text[at]) == std::string_view::npos); ++at) {
            if (text[at] == '"') is_in_marks = !is_in_marks;
            else word += text[at];
        }
        if (word.empty() || (word[0] != '-' && word[0] != '/')) continue;
        if (word.size() > 1 && word[1] == '?') word.erase(1, 1);         // (a linker that does not know the option says nothing)
        const std::size_t colon = std::min(word.find(':'), word.size());
        const std::string option = lower(std::string_view(word).substr(1, colon - 1)), value = colon < word.size() ? word.substr(colon + 1) : std::string();
        if (option == "defaultlib") module.libraries.push_back(value);
        else if (option == "export") module.exports.push_back(read_export(value));
        else if (option == "include") module.wanted.push_back(value);
        else if (option == "entry") module.entry = value;
        else if (const std::size_t equals = value.find('='); option == "merge" && equals != std::string::npos) module.merged_sections.emplace_back(value.substr(0, equals), value.substr(equals + 1));
    }
}

}  // namespace cb::build::linking
