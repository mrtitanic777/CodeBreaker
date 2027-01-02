// build/microsoft_cpp.cpp -- see microsoft_cpp.hpp.
#include "build/microsoft_cpp.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <iterator>
#include <mutex>
#include <optional>

#include "core/parallel.hpp"
#include "core/text.hpp"
#include "symbols/libraries/coff.hpp"

namespace cb::build::module::microsoft {

namespace coff = symbols::libraries::coff;

namespace {

constexpr std::uint16_t kFunctionType = 0x20;

bool opens_function(std::string_view line) { return !line.empty() && std::isspace(static_cast<unsigned char>(line[0])) == 0 && line.ends_with("{"); }

// The names a heading `int *CDialog::sub_001740(int a1) {` gives its function, as the compiler's begin.
std::vector<std::string> names_in(std::string_view heading) {
    const std::size_t open = heading.find('(');
    if (open == std::string_view::npos) return {};
    std::string_view name = text::trim(heading.substr(0, open));
    if (const std::size_t space = name.find_last_of(" *&"); space != std::string_view::npos) name.remove_prefix(space + 1);
    if (name.empty() || name.find("operator") != std::string_view::npos) return {};
    const std::size_t of = name.rfind("::");
    if (of == std::string_view::npos) return {"_" + std::string(name), std::format("?{}@@", name)};
    const std::string own(name.substr(of + 2));
    std::string cls, innermost;
    for (std::string_view rest = name.substr(0, of); !rest.empty();) {
        const std::size_t at = rest.rfind("::");
        const std::string_view part = at == std::string_view::npos ? rest : rest.substr(at + 2);
        if (innermost.empty()) innermost = part;
        cls += std::string(part) + "@";
        rest = at == std::string_view::npos ? std::string_view() : rest.substr(0, at);
    }
    if (own == innermost) return {"??0" + cls + "@"};
    if (own == "~" + innermost) return {"??1" + cls + "@"};
    return {"?" + own + "@" + cls + "@"};
}

std::uint32_t word_at(ByteView b, std::size_t at) {
    return static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8 | static_cast<std::uint32_t>(b[at + 2]) << 16 |
           static_cast<std::uint32_t>(b[at + 3]) << 24;
}

// How long the code is without what fills up to the next function.
std::size_t length_of(ByteView code, const std::map<std::uint32_t, std::string>& fields) {
    const std::size_t least = fields.empty() ? 0 : fields.rbegin()->first + std::size_t{4};
    std::size_t n = code.size();
    while (n > least && (code[n - 1] == 0xCC || code[n - 1] == 0x90)) --n;
    return n;
}

bool in_field(const std::map<std::uint32_t, std::string>& fields, std::size_t at) {
    const auto next = fields.upper_bound(static_cast<std::uint32_t>(at));
    return next != fields.begin() && at < std::prev(next)->first + std::size_t{4};
}

std::map<std::uint32_t, std::string> fields_of(const coff::Object& object, const coff::Section& section) {
    std::map<std::uint32_t, std::string> out;
    for (const coff::Relocation& r : object.relocations(section))
        out[r.offset] = r.symbol < object.symbols().size() && object.symbols()[r.symbol] ? object.symbols()[r.symbol]->name : std::string();
    return out;
}

using Places = std::map<std::string, std::set<std::uint64_t>>;

// Whether a symbol is at `rva`, as far as its name says where it is: an address (`_data_43bc08`, `_g43bc20`), a number (`_sub_001000`), or a
// function of the source (`places`). A name that says nothing is taken.
bool may_be_at(const std::string& symbol, std::uint64_t rva, std::uint64_t image_base, const Places& places) {
    constexpr std::size_t kDigits = 6;
    if (const auto at = places.find(name_without_types(symbol)); at != places.end()) return at->second.contains(rva);
    const std::pair<std::string_view, std::uint64_t> numbered[] = {{"_data_", image_base}, {"_g", image_base}, {"_sub_", 0}};
    for (const auto& [start, base] : numbered) {
        if (!symbol.starts_with(start)) continue;
        const std::string_view rest = std::string_view(symbol).substr(start.size());
        const std::string_view digits = rest.substr(0, rest.find('@'));
        if (digits.size() != kDigits) continue;
        if (const auto named = text::parse_int<std::uint64_t>(digits, 16)) return *named == rva + base;
    }
    return true;
}

// The fields that hold a distance (of a call, a jump), not an address.
std::set<std::uint32_t> distances_of(const coff::Object& object, const coff::Section& section) {
    constexpr std::uint16_t kRelative = 20;   // (IMAGE_REL_I386_REL32)
    std::set<std::uint32_t> out;
    for (const coff::Relocation& r : object.relocations(section))
        if (r.type == kRelative) out.insert(r.offset);
    return out;
}

// Where the original's code at `rva` leads in the field at `at` of it (an RVA); `code`: the compiler's, which has what is added to the symbol.
std::uint64_t leads_to(ByteView theirs, ByteView code, std::uint32_t at, bool distance, std::uint64_t rva, std::uint64_t image_base) {
    const std::uint32_t from = distance ? static_cast<std::uint32_t>(rva) + at + 4U : 0U - static_cast<std::uint32_t>(image_base);
    return static_cast<std::uint32_t>(word_at(theirs, at) - word_at(code, at) + from);
}

constexpr std::string_view kMadeBeforeMain = "// made before main, at 0x", kMadeFunction = "_$E";

// The places a function that runs before main hands on to: what it calls and jumps to, and what it gives the runtime to call at the end.
void places_from(const formats::pe::Image& original, std::uint64_t rva, int depth, std::set<std::uint64_t>& out) {
    constexpr int kDeepest = 4;
    constexpr std::size_t kLooked = 24;
    constexpr std::uint8_t kFrame[] = {0x55, 0x8B, 0xEC, 0x53, 0x56, 0x57};
    if (depth > kDeepest || out.contains(rva)) return;
    const std::optional<ByteView> code = original.read_rva(rva, kLooked);
    if (!code || code->size() < kLooked) return;
    out.insert(rva);
    const ByteView b = *code;
    for (std::size_t at = std::equal(std::begin(kFrame), std::end(kFrame), b.begin()) ? std::size(kFrame) : 0; at + 5 <= b.size(); at += 5) {
        const std::uint32_t word = word_at(b, at + 1);
        if (b[at] == 0x68) {   // (push OFFSET f / call atexit)
            if (word > original.header().image_base) places_from(original, word - original.header().image_base, depth + 1, out);
            return;
        }
        if (b[at] != 0xE8 && b[at] != 0xE9) return;
        places_from(original, static_cast<std::uint32_t>(static_cast<std::uint32_t>(rva) + static_cast<std::uint32_t>(at) + 5 + word), depth + 1, out);
        if (b[at] == 0xE9) return;
    }
}

}  // namespace

std::set<std::uint64_t> starts_before_main(std::string_view source, std::uint64_t image_base) {
    std::set<std::uint64_t> out;
    for (const std::string_view line : text::lines(source))
        if (line.starts_with(kMadeBeforeMain))
            if (const auto va = text::parse_int<std::uint64_t>(text::trim(line.substr(kMadeBeforeMain.size())), 16); va && *va >= image_base) out.insert(*va - image_base);
    return out;
}

std::map<std::uint64_t, CppFunction> functions_of_objects(ByteView data, const std::set<std::uint64_t>& starts, const formats::pe::Image& original) {
    std::map<std::uint64_t, CppFunction> out;
    std::set<std::uint64_t> places;
    for (const std::uint64_t start : starts) places_from(original, start, 0, places);
    if (places.empty()) return out;
    struct Made {
        CppFunction function;
        std::set<std::uint32_t> distances;
        bool placed = false;
    };
    std::vector<Made> made;
    const coff::Object object = coff::Object::parse(data);
    for (const auto& symbol : object.symbols()) {
        if (!symbol || symbol->type != kFunctionType || symbol->value != 0 || symbol->sec <= 0 || static_cast<std::size_t>(symbol->sec) > object.sections().size()) continue;
        if (!symbol->name.starts_with(kMadeFunction)) continue;
        const coff::Section& section = object.sections()[static_cast<std::size_t>(symbol->sec) - 1];
        Made m;
        m.function.symbol = symbol->name;
        m.function.fields = fields_of(object, section);
        m.distances = distances_of(object, section);
        const ByteView raw = object.raw_data(section);
        const std::size_t length = length_of(raw, m.function.fields);
        if (length == 0 || length > raw.size() || m.function.fields.empty()) continue;
        m.function.code.assign(raw.begin(), raw.begin() + static_cast<std::ptrdiff_t>(length));
        made.push_back(std::move(m));
    }
    std::map<std::string, std::uint64_t> where;   // a made function -> its place
    const std::uint64_t base = original.header().image_base;
    const auto is_at = [&](const Made& m, std::uint64_t rva) {
        const Bytes& code = m.function.code;
        const std::optional<ByteView> theirs = original.read_rva(rva, code.size());
        if (!theirs || theirs->size() != code.size()) return false;
        for (std::size_t i = 0; i < code.size(); ++i)
            if (code[i] != (*theirs)[i] && !in_field(m.function.fields, i)) return false;
        for (const auto& [at, symbol] : m.function.fields) {
            const std::uint64_t to = leads_to(*theirs, code, at, m.distances.contains(at), rva, base);
            if (symbol.starts_with(kMadeFunction)) {
                const auto placed = where.find(symbol);
                if (placed == where.end() || placed->second != to) return false;
            } else if (!may_be_at(symbol, to, base, {})) {
                return false;
            }
        }
        return true;
    };
    for (bool more = true; more;) {   // (one that hands on to another is found when that one is)
        more = false;
        for (Made& m : made) {
            if (m.placed) continue;
            const auto at = std::ranges::find_if(places, [&](std::uint64_t rva) { return is_at(m, rva); });
            if (at == places.end()) continue;
            m.placed = more = true;
            where.emplace(m.function.symbol, *at);
            out.emplace(*at, m.function);
        }
    }
    return out;
}

std::map<std::string, std::set<std::uint64_t>> places_of_functions(std::string_view source, std::uint64_t image_base) {
    std::map<std::string, std::set<std::uint64_t>> out;
    std::string_view heading;
    for (const std::string_view line : text::lines(source)) {
        if (opens_function(line)) {
            heading = line;
            const std::vector<std::string> names = names_in(line);
            constexpr std::string_view kNumbered = "_sub_";
            if (!names.empty() && names[0].starts_with(kNumbered))
                if (const auto rva = text::parse_int<std::uint64_t>(std::string_view(names[0]).substr(kNumbered.size()), 16))
                    for (const std::string& name : names) out[name].insert(*rva);
            continue;
        }
        constexpr std::string_view kAt = "// at 0x";
        const std::string_view said = text::trim(line);
        if (heading.empty() || !said.starts_with(kAt)) continue;
        if (const auto va = text::parse_int<std::uint64_t>(said.substr(kAt.size()), 16); va && *va >= image_base)
            for (const std::string& name : names_in(heading)) out[name].insert(*va - image_base);
        heading = {};
    }
    return out;
}

std::string name_without_types(std::string_view symbol) {
    if (!symbol.starts_with("?")) return std::string(symbol.substr(0, symbol.find('@', 1)));   // (`_sub_001000@8`)
    const std::size_t end = symbol.find("@@");
    return std::string(end == std::string_view::npos ? symbol : symbol.substr(0, end + 2));
}

std::size_t without_refused(std::vector<std::string>& lines, std::string_view file, std::string_view said) {
    std::set<std::size_t> starts;
    std::size_t objects = 0;
    for (const std::string_view line : text::lines(said)) {
        // `CDialog.cpp(226) : error C2446: ...`, `... : fatal error C1001: ...`
        const std::string named = std::string(file) + "(";
        const std::size_t at = line.find(named);
        if (at == std::string_view::npos || line.find("error C") == std::string_view::npos) continue;
        const std::string_view rest = line.substr(at + named.size());
        const auto number = text::parse_int<std::size_t>(rest.substr(0, rest.find(')')));
        if (!number || *number == 0 || *number > lines.size()) continue;
        if (*number >= 2 && lines[*number - 2].starts_with(kMadeBeforeMain)) {   // (an object's definition)
            if (!lines[*number - 1].empty()) ++objects;
            lines[*number - 1].clear();
            continue;
        }
        std::size_t start = *number - 1;
        while (start > 0 && !opens_function(lines[start])) --start;
        std::size_t end = start;
        while (end < lines.size() && lines[end] != "}") ++end;
        if (opens_function(lines[start]) && end < lines.size() && end + 1 >= *number) starts.insert(start);
    }
    for (const std::size_t start : starts)
        for (std::size_t k = start; k < lines.size(); ++k) {
            const bool last = lines[k] == "}";
            lines[k].clear();   // (the others keep their numbers)
            if (last) break;
        }
    return starts.size() + objects;
}

std::map<std::uint64_t, CppFunction> functions_with_the_originals_code(ByteView data, const Places& places, const Places& all, const formats::pe::Image& original) {
    const std::uint64_t base = original.header().image_base;
    std::map<std::uint64_t, CppFunction> out;
    const coff::Object object = coff::Object::parse(data);
    std::map<std::int16_t, std::size_t> functions_in;
    for (const auto& symbol : object.symbols())
        if (symbol && symbol->type == kFunctionType) ++functions_in[symbol->sec];
    for (const auto& symbol : object.symbols()) {
        if (!symbol || symbol->type != kFunctionType || symbol->value != 0 || symbol->sec <= 0 || static_cast<std::size_t>(symbol->sec) > object.sections().size()) continue;
        const auto at = places.find(name_without_types(symbol->name));
        if (at == places.end() || functions_in[symbol->sec] != 1) continue;   // (each has a section of its own: -Gy)
        const coff::Section& section = object.sections()[static_cast<std::size_t>(symbol->sec) - 1];
        if ((section.chars & coff::kSectionCode) == 0) continue;
        const ByteView raw = object.raw_data(section);
        CppFunction f{symbol->name, {}, {}, fields_of(object, section)};
        const std::size_t length = length_of(raw, f.fields);
        if (length == 0 || length > raw.size()) continue;
        f.code.assign(raw.begin(), raw.begin() + static_cast<std::ptrdiff_t>(length));
        const std::set<std::uint32_t> distances = distances_of(object, section);
        for (const std::uint64_t rva : at->second) {
            const std::optional<ByteView> theirs = original.read_rva(rva, length);
            if (!theirs || theirs->size() != length) continue;
            bool same = true;
            for (std::size_t i = 0; same && i < length; ++i) same = f.code[i] == (*theirs)[i] || in_field(f.fields, i);
            for (const auto& [field, name] : f.fields) same = same && may_be_at(name, leads_to(*theirs, f.code, field, distances.contains(field), rva, base), base, all);
            if (same) out.emplace(rva, f);
        }
    }
    return out;
}

Bytes object_of_cpp(const Bytes& instructions, const CppFunction& function) {
    const coff::Object object = coff::Object::parse(instructions);
    for (const coff::Section& section : object.sections()) {
        if ((section.chars & coff::kSectionCode) == 0 || section.size == 0) continue;
        const ByteView raw = object.raw_data(section);
        const std::map<std::uint32_t, std::string> theirs = fields_of(object, section);
        if (length_of(raw, theirs) != function.code.size()) return {};
        for (const auto& [at, symbol] : theirs)
            if (!function.fields.contains(at)) return {};
        for (const auto& [at, symbol] : function.fields)   // (`fs:[0]`: a number to MASM, a name to the compiler)
            if (!theirs.contains(at) && (symbol != "__except_list" || word_at(raw, at) != 0)) return {};
        Bytes out = instructions;
        for (std::size_t i = 0; i < function.code.size(); ++i)
            if (!in_field(function.fields, i)) out[section.ptr + i] = function.code[i];
        return out;
    }
    return {};
}

CppMade compile_cpp(const std::vector<std::pair<std::string, std::string>>& files, const std::vector<std::vector<std::string>>& ways,
                    const formats::pe::Image& original, const CppTools& tools, int workers) {
    constexpr std::string_view kSource = ".cpp";
    constexpr int kRounds = 12;   // (an error may hide others behind it)
    CppMade made;
    std::vector<const std::pair<std::string, std::string>*> sources;
    Places all;
    for (const auto& file : files) {
        tools.write(file.first, file.second);
        if (!file.first.ends_with(kSource)) continue;
        sources.push_back(&file);
        for (const auto& [name, at] : places_of_functions(file.second, original.header().image_base)) all[name].insert(at.begin(), at.end());
    }
    std::mutex hold;
    parallel::ThreadPool pool(static_cast<std::size_t>(std::max(1, workers)));
    parallel::parallel_for(pool, sources.size(), [&](std::size_t n) {
        const auto& [name, body] = *sources[n];
        const std::map<std::string, std::set<std::uint64_t>> places = places_of_functions(body, original.header().image_base);
        const std::set<std::uint64_t> starts = starts_before_main(body, original.header().image_base);
        if (places.empty() && starts.empty()) return;
        std::vector<std::string> lines;
        for (const std::string_view line : text::lines(body)) lines.emplace_back(line);
        const std::string stem = name.substr(0, name.size() - kSource.size());
        std::size_t refused = 0;
        std::string why;
        for (std::size_t way = 0; way < ways.size() && why.empty(); ++way) {
            const std::string object = std::format("{}_{}.obj", stem, way);
            bool ok = false;
            for (int round = 0; round < kRounds && !ok; ++round) {
                const auto [came, said] = tools.compile(ways[way], name, object);
                ok = came;
                if (ok) break;
                const std::size_t gone = without_refused(lines, name, said);
                if (gone == 0) {
                    why = name + ": " + std::string(text::trim(std::string_view(said).substr(0, 300)));
                    break;
                }
                refused += gone;
                tools.write(name, text::join(lines, "\n") + "\n");
            }
            if (!ok) {
                if (why.empty()) why = name + ": errors in too many of its functions";
                break;
            }
            const Bytes compiled = tools.read(object);
            std::map<std::uint64_t, CppFunction> found = functions_with_the_originals_code(compiled, places, all, original);
            found.merge(functions_of_objects(compiled, starts, original));
            const std::lock_guard lock(hold);
            for (auto& [rva, f] : found) {
                f.file = name;
                made.functions.emplace(rva, std::move(f));
            }
        }
        const std::lock_guard lock(hold);
        made.refused += refused;
        if (!why.empty()) made.not_compiled.push_back(why);
    });
    return made;
}

}  // namespace cb::build::module::microsoft
