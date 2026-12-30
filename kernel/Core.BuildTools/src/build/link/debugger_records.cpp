#include "build/link/debugger_records.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <string_view>
#include <tuple>
#include <utility>

#include "build/link/output.hpp"

namespace cb::build::linking {
namespace {

enum class Kind : std::uint16_t { Module = 0x120, Types = 0x121, Publics = 0x123, Symbols = 0x124, Lines = 0x127, Libraries = 0x128, Sections = 0x12D, PrecompiledTypes = 0x12F };
constexpr std::uint16_t kNoModule = 0xFFFF;
constexpr std::uint32_t kPublic32 = 0x203;          // the record of a name
constexpr std::uint32_t kFirstWord = 1;             // records begin with it: the version of the format

bool is_in_program(const Program& program, std::size_t module, const DebugPart& part) { return !part.with || !program.is_left_out(module, *part.with); }

// The records with the places in them filled in.
Bytes finished(const Program& program, std::size_t module, const DebugPart& part, const SectionsForDebugger& sections) {
    using What = DebugPart::Place::What;
    Bytes out = part.bytes;
    for (const DebugPart::Place& p : part.places) {
        const int size = p.what == What::Section ? 2 : 4;
        const auto put_number = [&](std::size_t v) { put_at(out, p.offset, number_at(out, p.offset, size) + static_cast<std::uint32_t>(v), size); };
        std::optional<Location> at;
        if (p.symbol.empty()) {
            if (!program.is_left_out(module, p.segment)) at = program.location(module, p.segment, p.displacement);
        } else if (const Symbol* const s = program.symbol(p.symbol)) {
            // (a number of its own is in the last segment of the table, which is none)
            if (s->place && !s->place->segment) put_number(p.what == What::Section ? sections.all.size() + 1 : s->place->offset);
            else if (s->place && !program.is_left_out(s->place->module, *s->place->segment)) at = program.location(*s);
        }
        if (!at) continue;
        put_number(p.what == What::Section ? sections.numbers[at->loaded] : p.what == What::Offset ? at->offset : program.loaded()[at->loaded].address + at->offset);
    }
    return out;
}

class Writer {
public:
    Writer(const Program& program, const SectionsForDebugger& sections, const std::vector<std::string>& libraries) : p_(program), sections_(sections), libraries_(libraries) {}

    Bytes run() {
        for (std::size_t m = p_.modules().size(); m-- > 0;)
            if (is_from_a_file(m)) order_.push_back(m);
        std::ranges::stable_sort(order_, {}, [&](std::size_t m) { return p_.library_of(m); });
        find_code();
        find_publics();
        find_made_modules();
        append(out_, as_bytes(std::string_view("NB05")));
        put(out_, 0, 4);
        // (LINK numbers the modules of the objects and then those of each library from the last to the first, and has the records of the last number in front)
        for (std::size_t i = order_.size(); i-- > 0;) records(i, DebugPart::Kind::PrecompiledTypes, Kind::PrecompiledTypes);
        for (std::size_t i = order_.size(); i-- > 0;) records(i, DebugPart::Kind::Symbols, Kind::Symbols);
        for (std::size_t i = order_.size(); i-- > 0;) records(i, DebugPart::Kind::Types, Kind::Types);
        for (const Made& m : made_) module(m);
        for (std::size_t i = 0; i < order_.size(); ++i) module(i);
        for (const Made& m : made_) publics(m);
        for (std::size_t i = 0; i < order_.size(); ++i) publics(i);
        libraries();
        segments();
        for (std::size_t i = 0; i < order_.size(); ++i) lines(i);
        directory();
        return std::move(out_);
    }

private:
    struct Entry {
        Kind kind = Kind::Module;
        std::uint16_t module = kNoModule;
        std::uint32_t at = 0, size = 0;
    };
    struct Stretch {
        std::uint16_t section = 0;
        std::uint32_t begin = 0, size = 0;
        std::size_t first = 0;                                          // the first of the module's segments that is in it
    };
    struct Made {
        std::string file, name;                                         // (the name: of the table of the exports)
    };
    // Lines of one file, by the addresses of the program.
    struct Lines {
        std::uint16_t section = 0;
        std::uint32_t begin = 0, last = 0;
        std::vector<LineRun::Line> all;
    };

    std::uint16_t number(const Made* m) const { return static_cast<std::uint16_t>(m - made_.data() + 1); }
    bool is_from_a_file(std::size_t m) const { return !p_.is_imports(m) && m != p_.debug_directory() && !p_.modules()[m].file.empty(); }
    std::uint16_t number(std::size_t i) const { return static_cast<std::uint16_t>(made_.size() + i + 1); }
    void begin(Kind kind, std::uint16_t module) { entries_.push_back({.kind = kind, .module = module, .at = static_cast<std::uint32_t>(out_.size())}); }
    void end() { entries_.back().size = static_cast<std::uint32_t>(out_.size()) - entries_.back().at; }

    // The code of each module: what fills the gap up to the next module belongs to the one before it.
    void find_code() {
        code_.resize(p_.modules().size());
        for (const LoadedSegment& l : p_.loaded()) {
            if (!l.is_code) continue;
            const std::uint16_t section = sections_.numbers[static_cast<std::size_t>(&l - p_.loaded().data())];
            std::vector<std::tuple<std::uint32_t, std::uint32_t, std::size_t, std::size_t>> parts;  // from, to, module, segment
            for (const std::size_t c : l.combined)
                for (const CombinedSegment::Part& part : p_.segments()[c].parts) {
                    const std::uint32_t at = p_.segments()[c].offset + part.offset;
                    parts.emplace_back(at, at + p_.modules()[part.module].segments[part.segment].size, part.module, part.segment);
                }
            std::ranges::sort(parts);
            for (std::size_t i = 0; i < parts.size();) {
                const auto [from, to, module, segment] = parts[i];
                std::uint32_t last = to;
                std::size_t first = segment;
                for (++i; i < parts.size() && std::get<2>(parts[i]) == module; ++i) {
                    last = std::get<1>(parts[i]);
                    first = std::min(first, std::get<3>(parts[i]));
                }
                if (i < parts.size()) last = std::get<0>(parts[i]);
                code_[module].push_back({section, from, last - from, first});
            }
        }
        // (LINK has the last of an object's sections in front)
        for (std::vector<Stretch>& c : code_) std::ranges::stable_sort(c, std::ranges::greater{}, &Stretch::first);
    }

    // Each module's names: from the last letter to the first, and behind them the variables that any module may define. The modules of one DLL give theirs together.
    void find_publics() {
        publics_.resize(p_.modules().size());
        std::map<std::pair<std::size_t, std::string_view>, std::size_t> first;
        std::vector<std::size_t> speaker(p_.modules().size());
        for (const std::size_t m : order_) speaker[m] = p_.library_of(m) == 0 ? m : first.emplace(std::pair(p_.library_of(m), std::string_view(p_.modules()[m].name)), m).first->second;
        std::vector<std::vector<const Symbol*>> own(p_.modules().size()), common(p_.modules().size());
        for (auto s = p_.symbols().rbegin(); s != p_.symbols().rend(); ++s) {
            const Symbol& symbol = s->second;
            if (!symbol.place || !symbol.place->segment || p_.is_left_out(symbol.place->module, *symbol.place->segment)) continue;
            if (!p_.is_common(symbol)) own[symbol.place->module].push_back(&symbol);
            else if (!symbol.users.empty()) common[symbol.users.front()].push_back(&symbol);
        }
        for (const std::size_t m : order_) {
            std::ranges::sort(common[m], {}, [&](const Symbol* s) { return p_.location(*s)->offset; });
            auto& all = publics_[speaker[m]];
            all.insert(all.end(), own[m].begin(), own[m].end());
            all.insert(all.end(), common[m].begin(), common[m].end());
        }
    }

    void records(std::size_t i, DebugPart::Kind wanted, Kind kind) {
        bool is_there = false;
        for (const DebugPart& part : p_.modules()[order_[i]].debug_parts) {
            if (part.kind != wanted || part.bytes.size() <= 4 || !is_in_program(p_, order_[i], part)) continue;
            const Bytes bytes = finished(p_, order_[i], part, sections_);
            // (the word at the beginning is there once, and only the first section of a module has it)
            if (!is_there) begin(kind, number(i));
            is_there = true;
            append(out_, bytes);
        }
        if (is_there) end();
    }

    void module(std::size_t i) {
        const ObjectModule& m = p_.modules()[order_[i]];
        const std::vector<Stretch>& code = code_[order_[i]];
        const std::size_t library = p_.library_of(order_[i]);
        begin(Kind::Module, number(i));
        put(out_, 0, 2);                                                // (no overlay)
        put(out_, library == 0 ? 0 : static_cast<std::uint32_t>(library) + 1, 2);
        put(out_, static_cast<std::uint32_t>(code.size()), 2);
        append(out_, as_bytes(std::string_view("CV")));
        for (const Stretch& s : code) {
            put(out_, s.section, 2);
            put(out_, 0, 2);
            put(out_, s.begin, 4);
            put(out_, s.size, 4);
        }
        put_text(out_, m.is_member ? m.name : m.file);
        end();
    }

    // What LINK turns into objects or makes itself stands in front of the rest: the .exp file that it makes with the import library, and the resources.
    void find_made_modules() {
        if (sections_.exports) {
            const std::string& output = p_.plan().output;
            const std::string stem = output.substr(0, std::min(output.rfind('.'), output.size()));
            made_.push_back({.file = stem + ".exp", .name = stem.substr(stem.find_last_of("/\\:") + 1) + "_EXPORTS"});
        }
        if (!p_.plan().resources.empty()) made_.push_back({.file = p_.plan().resources, .name = {}});
    }
    void module(const Made& m) {
        begin(Kind::Module, number(&m));
        put(out_, 0, 2);
        put(out_, 0, 2);
        put(out_, 0, 2);
        append(out_, as_bytes(std::string_view("CV")));
        put_text(out_, m.file);
        end();
    }
    void publics(const Made& m) {
        begin(Kind::Publics, number(&m));
        put(out_, kFirstWord, 4);
        if (!m.name.empty()) name(m.name, *sections_.exports, 0);
        end();
    }
    void name(std::string_view name, std::uint16_t section, std::uint32_t offset) {
        const std::size_t record = out_.size();
        put(out_, 0, 2);
        put(out_, kPublic32, 2);
        put(out_, offset, 4);
        put(out_, section, 2);
        put(out_, 0, 2);                                                // (its type is not known)
        put_text(out_, name);
        put_at(out_, record, static_cast<std::uint32_t>(out_.size() - record - 2), 2);
    }

    void publics(std::size_t i) {
        if (publics_[order_[i]].empty()) return;
        begin(Kind::Publics, number(i));
        put(out_, kFirstWord, 4);
        for (const Symbol* const s : publics_[order_[i]]) {
            const Location at = *p_.location(*s);
            name(s->name, sections_.numbers[at.loaded], at.offset);
        }
        end();
    }

    void libraries() {
        begin(Kind::Libraries, kNoModule);
        put_text(out_, {});
        for (const std::string& name : libraries_) put_text(out_, name);
        end();
    }

    void segments() {
        constexpr std::uint32_t kRead = 1, kWrite = 2, kExecute = 4, kIs32 = 8, kSelector = 0x100, kAbsolute = 0x200, kNone = 0xFFFF;
        begin(Kind::Sections, kNoModule);
        const auto count = static_cast<std::uint32_t>(sections_.all.size()) + 1;
        put(out_, count, 2);
        put(out_, count, 2);
        const auto one = [&](std::uint32_t flags, std::uint32_t frame, std::uint32_t size) {
            put(out_, flags, 2);
            put(out_, 0, 2);
            put(out_, 0, 2);
            put(out_, frame, 2);
            put(out_, kNone, 2);
            put(out_, kNone, 2);
            put(out_, 0, 4);
            put(out_, size, 4);
        };
        std::uint32_t frame = 0;
        for (const auto& [flags, size] : sections_.all) {
            using namespace section_flags;
            one(kSelector | kIs32 | ((flags & kReadable) != 0 ? kRead : 0) | ((flags & kWritable) != 0 ? kWrite : 0) | ((flags & kExecutable) != 0 ? kExecute : 0), ++frame, size);
        }
        one(kAbsolute | kIs32, 0, 0xFFFFFFFF);
        end();
    }

    // The lines of each source file, by stretches of code.
    void lines(std::size_t i) {
        const std::size_t m = order_[i];
        std::vector<std::pair<std::string_view, std::vector<Lines>>> files;
        std::size_t count = 0;
        for (const LineRun& run : p_.modules()[m].line_runs) {
            if (p_.is_left_out(m, run.segment) || run.lines.empty()) continue;
            auto file = std::ranges::find(files, std::string_view(run.file), [](const auto& f) { return f.first; });
            if (file == files.end()) file = files.insert(files.end(), {run.file, {}});
            Lines l{.section = sections_.numbers[p_.location(m, run.segment, 0).loaded], .begin = p_.location(m, run.segment, run.lines.front().offset).offset, .last = p_.location(m, run.segment, run.end).offset - 1, .all = run.lines};
            for (LineRun::Line& line : l.all) line.offset = p_.location(m, run.segment, line.offset).offset;
            // (what goes on where another stretch ends is a part of it)
            const auto before = std::ranges::find_if(file->second, [&](const Lines& o) { return o.section == l.section && o.last + 1 == l.begin; });
            if (before != file->second.end()) {
                before->last = l.last;
                before->all.insert(before->all.end(), l.all.begin(), l.all.end());
                continue;
            }
            file->second.push_back(std::move(l));
            ++count;
        }
        if (files.empty()) return;
        begin(Kind::Lines, number(i));
        const std::size_t top = out_.size();
        const auto here = [&] { return static_cast<std::uint32_t>(out_.size() - top); };
        const auto stretch = [&](const Lines& run) {
            put(out_, run.begin, 4);
            put(out_, run.last, 4);
        };
        const auto fill = [&] {
            while (here() % 4 != 0) out_.push_back(0);
        };
        put(out_, static_cast<std::uint32_t>(files.size()), 2);
        put(out_, static_cast<std::uint32_t>(count), 2);
        const std::size_t places = out_.size();
        for (std::size_t f = 0; f < files.size(); ++f) put(out_, 0, 4);
        for (const auto& [name, runs] : files)
            for (const Lines& run : runs) stretch(run);
        for (const auto& [name, runs] : files)
            for (const Lines& run : runs) put(out_, run.section, 2);
        fill();
        for (std::size_t f = 0; f < files.size(); ++f) {
            const auto& [name, runs] = files[f];
            put_at(out_, places + 4 * f, here(), 4);
            put(out_, static_cast<std::uint32_t>(runs.size()), 2);
            put(out_, 0, 2);
            const std::size_t tables = out_.size();
            for (std::size_t r = 0; r < runs.size(); ++r) put(out_, 0, 4);
            for (const Lines& run : runs) stretch(run);
            put_text(out_, name);
            fill();
            for (std::size_t r = 0; r < runs.size(); ++r) {
                const Lines& run = runs[r];
                put_at(out_, tables + 4 * r, here(), 4);
                put(out_, run.section, 2);
                put(out_, static_cast<std::uint32_t>(run.all.size()), 2);
                for (const LineRun::Line& line : run.all) put(out_, line.offset, 4);
                for (const LineRun::Line& line : run.all) put(out_, line.number, 2);
                fill();
            }
        }
        end();
    }

    void directory() {
        constexpr std::uint32_t kHead = 16, kEntry = 12;
        constexpr Kind kOrder[] = {Kind::Module, Kind::Publics, Kind::Symbols, Kind::Lines, Kind::Types, Kind::PrecompiledTypes, Kind::Libraries, Kind::Sections};
        std::ranges::stable_sort(entries_, {}, [&](const Entry& e) { return std::tuple(std::ranges::find(kOrder, e.kind) - std::begin(kOrder), e.module); });
        put_at(out_, 4, static_cast<std::uint32_t>(out_.size()), 4);
        put(out_, kHead, 2);
        put(out_, kEntry, 2);
        put(out_, static_cast<std::uint32_t>(entries_.size()), 4);
        put(out_, 0, 4);
        put(out_, 0, 4);
        for (const Entry& e : entries_) {
            put(out_, static_cast<std::uint32_t>(e.kind), 2);
            put(out_, e.module, 2);
            put(out_, e.at, 4);
            put(out_, e.size, 4);
        }
        // (LINK itself does not write this end; the packing finds the information by it)
        append(out_, as_bytes(std::string_view("NB05")));
        put(out_, static_cast<std::uint32_t>(out_.size()) + 4, 4);
    }

    const Program& p_;
    const SectionsForDebugger& sections_;
    const std::vector<std::string>& libraries_;
    std::vector<std::size_t> order_;                                    // the modules from files, as they are numbered
    std::vector<Made> made_;                                            // numbered before them
    std::vector<std::vector<Stretch>> code_;                            // by module
    std::vector<std::vector<const Symbol*>> publics_;                   // by module
    std::vector<Entry> entries_;
    Bytes out_;
};

}  // namespace

Bytes frame_records(const Program& program) {
    constexpr std::size_t kSize = 16;
    std::vector<Bytes> all;
    for (std::size_t m = 0; m < program.modules().size(); ++m)
        for (const DebugPart& part : program.modules()[m].debug_parts) {
            if (part.kind != DebugPart::Kind::Frames || !is_in_program(program, m, part)) continue;
            const Bytes bytes = finished(program, m, part, {});
            for (std::size_t at = 0; at + kSize <= bytes.size(); at += kSize) all.emplace_back(bytes.begin() + static_cast<std::ptrdiff_t>(at), bytes.begin() + static_cast<std::ptrdiff_t>(at + kSize));
        }
    std::ranges::stable_sort(all, {}, [](const Bytes& record) { return number_at(record, 0, 4); });
    Bytes out;
    for (const Bytes& record : all) append(out, record);
    return out;
}

Bytes code_view(const Program& program, const SectionsForDebugger& sections, const std::vector<std::string>& libraries) { return Writer(program, sections, libraries).run(); }

}  // namespace cb::build::linking
