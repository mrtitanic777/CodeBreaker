// symbols/windows_headers.cpp -- see windows_headers.hpp.
#include "symbols/windows_headers.hpp"

#include <algorithm>
#include <cstdint>
#include <format>
#include <set>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::symbols::windows_headers {
namespace {

using std::string;
using std::string_view;

bool is_name_char(char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; }

// The names in a type's text, `struct X` as "X".
std::vector<string> names_in(string_view type) {
    std::vector<string> out;
    for (std::size_t at = 0; at < type.size();) {
        std::size_t end = at;
        while (end < type.size() && is_name_char(type[end])) ++end;
        if (end == at) {
            ++at;
            continue;
        }
        out.emplace_back(type.substr(at, end - at));
        at = end;
    }
    return out;
}

bool is_word_of_c(string_view word) {
    static const std::set<string_view> words = {"void", "char",   "short", "int",  "long",    "float",    "double", "signed", "unsigned", "const", "far",   "near",
                                                "huge", "struct", "union", "enum", "__int64", "volatile", "CONST",  "VOID",   "FAR",      "NEAR",  "_huge", "register"};
    return words.contains(word) || (word.front() >= '0' && word.front() <= '9');
}

string declared(string_view type, string_view before, string_view name, string_view after) {
    string out(type);
    if (!before.empty()) out += ' ' + string(before);
    if (!name.empty()) out += (before.ends_with('*') || before.ends_with('(') ? "" : " ") + string(name);
    return out + string(after);
}

// A number as C writes it: the lists have it without a sign; an L stays, a long is another type in 16 bits.
string number(string_view text) {
    const bool is_long = text.ends_with('L');
    if (is_long) text.remove_suffix(1);
    const char* const last = is_long ? "L" : "";
    const auto value = text::parse_int<std::int64_t>(text, 10);
    if (!value) throw FormatError("windows declarations", 0, std::format("'{}' is no number", text));
    if (*value < 0) return std::format("({}{})", *value, last);
    return *value < 10 ? std::format("{}{}", *value, last) : std::format("0x{:X}{}", *value, last);
}

string guard_of(string_view header, bool is_16) {   // programs ask for the first
    if (header == "windows.h") return is_16 ? "_INC_WINDOWS" : "_WINDOWS_";
    string name = "_INC_WINDOWS_" + text::upper(header);
    std::replace_if(name.begin(), name.end(), [](char c) { return !is_name_char(c); }, '_');
    return name;
}

}  // namespace

WindowsHeaders WindowsHeaders::read(const std::filesystem::path& folder) {
    const auto list = folder / "windows32.txt", more = folder / "declared32.txt";
    if (!fs::is_file(list) || !fs::is_file(more)) return {};
    return parse(fs::read_text(list), fs::read_text(more));
}

WindowsHeaders WindowsHeaders::read16(const std::filesystem::path& folder) {
    const auto list = folder / "windows16.txt", more = folder / "declared16.txt";
    if (!fs::is_file(list) || !fs::is_file(more)) return {};
    return parse(fs::read_text(list), fs::read_text(more), true);
}

WindowsHeaders WindowsHeaders::parse(string_view functions_and_numbers, string_view declared_text, bool is_16) {
    WindowsHeaders out;
    out.is_16_ = is_16;
    const auto lines = [](string_view text, const auto& each) {
        std::size_t number = 0;
        for (string_view line : text::split(text, '\n')) {
            ++number;
            if (line.ends_with('\r')) line.remove_suffix(1);
            if (line.empty()) continue;
            std::vector<string> cells;
            for (const string_view cell : text::split(line, '\t')) cells.emplace_back(cell);
            if (cells[0].size() != 1 || cells.size() < 3) throw FormatError("windows declarations", number, "no entry");
            each(cells);
        }
    };
    lines(declared_text, [&](std::vector<string>& cells) {
        const char kind = cells[0][0];
        cells.erase(cells.begin());
        out.entries_.push_back({kind, std::move(cells)});
    });
    // The types a function may use, and the names that are taken; at first those of the C library's headers.
    std::set<string, std::less<>> types = {"size_t", "wchar_t", "va_list"}, taken = {"NULL"};
    for (const Entry& e : out.entries_)
        if (e.kind == 'I' && e.cell(2) == "part") out.part_of_.emplace(e.cells[0], e.cells[1]);
    const auto whole = [&](const string& header) {
        const auto part = out.part_of_.find(header);
        return part == out.part_of_.end() ? header : part->second;
    };
    for (const Entry& e : out.entries_) {
        if (e.kind == 'I') {
            if (e.cell(2) != "part") out.headers_[e.cells[0]].needs.push_back({e.cells[1], e.cell(2)});
            continue;
        }
        out.headers_[whole(e.cells[1])].entries.push_back(&e);
        if (e.kind == 'T' || e.kind == 'H') types.insert(e.cells[0]);
        if (e.kind == 'Y') out.interfaces_.emplace(e.cells[0], &e);
        if (e.kind == 'Y') taken.insert("IID_" + e.cells[0]);
        if (e.kind == 'L' && e.cell(2).starts_with("typedef ")) types.insert(names_in(e.cell(2)).back());
        if (e.kind == 'L' && e.cell(2).starts_with("#define ")) taken.insert(names_in(e.cell(2)).at(1));
        if (e.kind == 'R' || e.kind == 'E') {
            types.insert(e.cells[0]);
            if (e.cells[0].starts_with('#')) out.nameless_.emplace(e.cells[0], &e);
        }
        if (e.kind == 'E')
            for (std::size_t k = 2; k < e.cells.size(); k += 2) taken.insert(e.cells[k]);
        else
            taken.insert(e.cells[0]);
    }
    if (out.headers_.empty()) return out;
    lines(functions_and_numbers, [&](std::vector<string>& cells) {
        if (cells[0] == "C") {
            if (cells.size() < 4) throw FormatError("windows declarations", 0, "a number without a header");
            const auto header = out.headers_.find(whole(cells[3]));
            if (header != out.headers_.end() && cells.size() < 5 && taken.insert(cells[1]).second) header->second.numbers.push_back(cells);
        } else if (cells[0] == "F") {
            if (cells.size() < 8) throw FormatError("windows declarations", 0, "a function without its header");
            const auto header = out.headers_.find(whole(cells[5]));
            // (one no DLL of the time exports is newer, or is not in Windows itself; WinMain is the program's)
            if (header == out.headers_.end() || (cells[6].empty() && cells[7] != "the program's own") || taken.contains(cells[1])) return;
            const auto known = [&](string_view type) {
                const std::vector<string> names = names_in(type);
                return std::all_of(names.begin(), names.end(), [&](const string& n) { return is_word_of_c(n) || types.contains(n); });
            };
            bool all = known(cells[2]);
            for (std::size_t k = 8; k < cells.size() && all; k += 2) all = known(cells[k]);
            if (all) header->second.functions.push_back(cells);
        }
    });
    return out;
}

std::vector<string> WindowsHeaders::names() const {
    std::vector<string> out;
    for (const auto& [name, header] : headers_) out.push_back(name);
    for (const auto& [name, other] : part_of_) out.push_back(name);
    return out;
}

// The record or enum without a tag a type names; null when it names none.
const WindowsHeaders::Entry* WindowsHeaders::nameless_in(string_view type) const {
    const std::size_t at = type.find('#');
    if (at == string_view::npos) return nullptr;
    const auto found = nameless_.find(type.substr(at));
    if (found == nameless_.end()) throw FormatError("windows declarations", 0, std::format("'{}' is not described", type));
    return found->second;
}

// The type, with a record or enum that has no tag written out.
string WindowsHeaders::written_out(const string& type, int depth) const {
    const Entry* within = nameless_in(type);
    return within == nullptr ? type : type.substr(0, type.find('#')) + body_of(*within, depth);
}

string WindowsHeaders::body_of(const Entry& record, int depth) const {
    if (depth > 20) throw FormatError("windows declarations", 0, "a record within itself");
    const string margin(static_cast<std::size_t>(depth) * 4 + 4, ' ');
    string out = "{\n";
    if (record.kind == 'E') {
        for (std::size_t k = 2; k + 1 < record.cells.size(); k += 2) out += std::format("{}{} = {},\n", margin, record.cells[k], record.cells[k + 1]);
        if (out.ends_with(",\n")) out.erase(out.size() - 2, 1);
    } else {
        for (std::size_t k = 4; k < record.cells.size(); k += 4)
            out += margin + declared(written_out(record.cells[k], depth + 1), record.cell(k + 1), record.cell(k + 2), record.cell(k + 3)) + ";\n";
    }
    return out + margin.substr(4) + "}";
}

// An interface and those it comes from, the first one first.
std::vector<const WindowsHeaders::Entry*> WindowsHeaders::bases_and(const Entry& interface_entry) const {
    std::vector<const Entry*> out;
    for (const Entry* e = &interface_entry;;) {
        out.insert(out.begin(), e);
        const string base = e->cell(2);
        if (base.empty()) return out;
        const auto found = interfaces_.find(base);
        if (found == interfaces_.end() || out.size() > 20) throw FormatError("windows declarations", 0, std::format("{}: '{}' is no interface", e->cells[0], base));
        e = found->second;
    }
}

// The class for C++; for C the table of its functions, those of its bases first, and with COBJMACROS a macro for each.
string WindowsHeaders::interface_of(const Entry& entry) const {
    constexpr std::size_t FIRST_METHOD = 4;
    const string& name = entry.cells[0];
    string methods, table, macros;
    for (std::size_t k = FIRST_METHOD; k < entry.cells.size(); k += 3)
        methods += std::format("    virtual {} __stdcall {}({}) = 0;\n", entry.cells[k], entry.cell(k + 1), entry.cell(k + 2).empty() ? "void" : entry.cell(k + 2));
    for (const Entry* e : bases_and(entry))
        for (std::size_t k = FIRST_METHOD; k < e->cells.size(); k += 3) {
            const string method = e->cell(k + 1), parameters = e->cell(k + 2);
            table += std::format("    {} (__stdcall *{})({} *{}{});\n", e->cells[k], method, name, parameters.empty() ? "" : ", ", parameters);
            string given;
            int depth = 0, count = parameters.empty() ? 0 : 1;
            for (const char c : parameters) {
                depth += c == '(' ? 1 : c == ')' ? -1 : 0;
                count += c == ',' && depth == 0 ? 1 : 0;
            }
            for (int i = 1; i <= count; ++i) given += std::format(", a{}", i);
            macros += std::format("#define {0}_{1}(object{2}) (object)->lpVtbl->{1}(object{2})\n", name, method, given);
        }
    const string base = entry.cell(2).empty() ? "" : " : public " + entry.cell(2);
    return std::format("extern const IID IID_{0};\n#if defined(__cplusplus) && !defined(CINTERFACE)\nstruct {0}{1} {{\npublic:\n{2}}};\n#else\n"
                       "typedef struct {0}Vtbl {{\n{3}}} {0}Vtbl;\nstruct {0} {{\n    CONST_VTBL struct {0}Vtbl *lpVtbl;\n}};\n#ifdef COBJMACROS\n{4}#endif\n#endif\n",
                       name, base, methods, table, macros);
}

// The lines before and after a record that is packed in another way than the text around it. (The 16-bit compiler keeps no stack of them.)
string WindowsHeaders::packed(const string& packing, const string& record) const {
    if (packing == (is_16_ ? "" : "8")) return record;
    return is_16_ ? std::format("#pragma pack({})\n{}#pragma pack()\n", packing, record) : std::format("#pragma pack(push, {})\n{}#pragma pack(pop)\n", packing, record);
}

void WindowsHeaders::write(string& out, const Entry& e) const {
    const string& name = e.cells[0];
    switch (e.kind) {
        case 'T': {
            if (e.cell(5) == "strict") out += std::format("#ifndef STRICT\ntypedef FARPROC {};\n#else\n", name);
            const Entry* within = nameless_in(e.cell(2));
            const string packing = within != nullptr && within->kind == 'R' ? within->cell(3) : is_16_ ? "" : "8";
            out += packed(packing, "typedef " + declared(written_out(e.cell(2), 0), e.cell(3), name, e.cell(4)) + ";\n");
            if (e.cell(5) == "strict") out += "#endif\n";
            return;
        }
        case 'H':
            if (is_16_) {
                const bool is_far = e.cell(2) == "far";
                out += std::format("#ifdef STRICT\ntypedef const struct {0}__ {{ int none; }} {1} *{0};\n#else\ntypedef {2} {0};\n#endif\n", name, is_far ? "__far" : "__near",
                                   is_far ? "DWORD" : "UINT");
                return;
            }
            out += std::format("#ifdef STRICT\ntypedef struct {0}__ {{ int none; }} *{0};\n#else\ntypedef HANDLE {0};\n#endif\n", name);
            return;
        case 'R': {
            if (name.starts_with('#')) return;
            out += packed(e.cell(3), std::format("{} {} {};\n", e.cell(2), name, body_of(e, 0)));
            return;
        }
        case 'E':
            if (!name.starts_with('#')) out += std::format("enum {} {};\n", name, body_of(e, 0));
            return;
        case 'N':
            if (e.cell(2) == "=resource") out += std::format("#define {} MAKEINTRESOURCE({})\n", name, e.cell(3));
            else if (e.cell(2).empty()) out += std::format("#define {} {}\n", name, number(e.cell(3)));
            else out += std::format("#define {} (({}){})\n", name, e.cell(2), number(e.cell(3)));
            return;
        case 'Z':
            out += e.cell(2) == "t" ? std::format("#define {} TEXT(\"{}\")\n", name, e.cell(3)) : std::format("#define {} {}\"{}\"\n", name, e.cell(2) == "w" ? "L" : "", e.cell(3));
            return;
        case 'M':
            out += std::format("#define {}{} {}\n", name, e.cell(2), e.cell(3));
            return;
        case 'L':
            out += e.cell(2) + "\n";
            return;
        case 'Y':
            out += interface_of(e);
            return;
        case 'G':
            out += std::format("extern const GUID {};\n", name);
            return;
        case 'A':
        case 'U':   // (with those of its header, below)
            return;
        default:
            throw FormatError("windows declarations", 0, std::format("'{}' is no kind of entry", e.kind));
    }
}

std::optional<string> WindowsHeaders::text(string_view file) const {
    const string asked = text::lower(file);
    if (const auto part = part_of_.find(asked); part != part_of_.end()) return std::format("#include <{}>\n", part->second);
    const auto found = headers_.find(asked);
    if (found == headers_.end()) return std::nullopt;
    const Header& header = found->second;
    const string guard = guard_of(found->first, is_16_);
    // (windows.h goes before the guard: at its end it includes others, and they may need this one)
    string out;
    if (std::ranges::any_of(header.needs, [](const Needed& n) { return n.header == "windows.h" && n.when.empty(); })) out += "#include <windows.h>\n";
    out += std::format("#ifndef {0}\n#define {0}\n", guard);
    for (const Needed& n : header.needs)
        if (n.when.empty() && n.header != "windows.h") out += std::format("#include <{}>\n", n.header);
    out += "#ifdef __cplusplus\nextern \"C\" {\n#endif\n";
    if (!is_16_) out += "#pragma pack(push, 8)\n";
    for (const std::vector<string>& c : header.numbers) out += std::format("#define {} {}\n", c[1], number(c[2]));
    std::map<string_view, const Entry*> wide;
    for (const Entry* e : header.entries)
        if (e->kind == 'U') wide.emplace(e->cells[0], e);
    for (const Entry* e : header.entries) {
        const auto other = e->kind == 'T' ? wide.find(e->cells[0]) : wide.end();
        if (other == wide.end()) {
            write(out, *e);
            continue;
        }
        out += "#ifdef UNICODE\n";
        write(out, Entry{'T', other->second->cells});
        out += "#else\n";
        write(out, *e);
        out += "#endif\n";
    }
    for (const std::vector<string>& c : header.functions) {
        string parameters;
        for (std::size_t k = 8; k < c.size(); k += 2) parameters += (parameters.empty() ? "" : ", ") + c[k];
        const string head = is_16_ ? std::format("{} __far __{}", c[2], c[3] == "cdecl" ? "cdecl" : "pascal") : std::format("__declspec(dllimport) {} __{}", c[2], c[3]);
        out += std::format("{} {}({});\n", head, c[1], parameters.empty() ? "void" : parameters);
    }
    string narrow, broad;
    for (const Entry* e : header.entries) {
        if (e->kind != 'A') continue;
        narrow += std::format("#define {0} {0}A\n", e->cells[0]);
        broad += std::format("#define {0} {0}W\n", e->cells[0]);
    }
    if (!narrow.empty()) out += "#ifdef UNICODE\n" + broad + "#else\n" + narrow + "#endif\n";
    if (!is_16_) out += "#pragma pack(pop)\n";
    out += "#ifdef __cplusplus\n}\n#endif\n";
    for (const Needed& n : header.needs) {
        if (n.when == "after") out += std::format("#include <{}>\n", n.header);
        if (n.when.starts_with("if ")) out += std::format("#if {}\n#include <{}>\n#endif\n", n.when.substr(3), n.header);
        if (n.when == "full") out += std::format("#ifndef WIN32_LEAN_AND_MEAN\n#include <{}>\n#endif\n", n.header);
    }
    return out + "#endif\n";
}

}  // namespace cb::symbols::windows_headers
