// windows_libraries.cpp -- see windows_libraries.hpp.
#include "symbols/windows_libraries.hpp"

#include <algorithm>
#include <format>
#include <optional>
#include <utility>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "symbols/windows_declarations.hpp"

namespace cb::symbols::windows_libraries {
namespace {

using std::string;
using std::string_view;

// The bytes an argument of this type takes on the stack.
int bytes_of(string_view type, const windows_declarations::Declarations& list) {
    if (type.find('*') != string_view::npos) return 4;
    string word;
    for (const string_view w : text::split(type, ' ')) {
        if (w.empty() || w == "const" || w == "CONST" || w == "struct" || w == "IN" || w == "OUT") continue;
        word = w;
    }
    for (const string_view eight : {"double", "DOUBLE", "DATE", "LONGLONG", "ULONGLONG", "DWORDLONG", "__int64", "CY", "LARGE_INTEGER", "ULARGE_INTEGER"})
        if (word == eight) return 8;
    if (const auto wide = list.wide_types.find(word); wide != list.wide_types.end()) return wide->second;
    if (list.structures.pointers.find(word) != nullptr) return 4;
    const auto* const layout = list.structures.structs.find(word);
    if (layout == nullptr || !layout->has_value()) return 4;
    return static_cast<int>(((*layout)->size + 3) / 4 * 4);
}

string stem_of(string_view library) {
    string stem = text::lower(library);
    if (const std::size_t at = stem.find_last_of("/\\"); at != string::npos) stem.erase(0, at + 1);
    if (stem.ends_with(".lib")) stem.resize(stem.size() - 4);
    return stem;
}

// "KERNEL.3" as module and number.
NumberedFunction numbered(string symbol, string_view place) {
    const std::size_t dot = place.find('.');
    const auto number = dot == string_view::npos ? std::nullopt : text::parse_int<int>(place.substr(dot + 1), 10);
    if (!number) throw FormatError("windows declarations", 0, std::format("'{}' is no module and number", place));
    return {std::move(symbol), string(place.substr(0, dot)), *number};
}

}  // namespace

string ImportedFunction::symbol() const { return is_stdcall ? std::format("_{}@{}", name, argument_bytes) : "_" + name; }

WindowsLibraries WindowsLibraries::read(const std::filesystem::path& folder) {
    const auto text_of = [](const std::filesystem::path& file) { return fs::is_file(file) ? fs::read_text(file) : string(); };
    return parse(text_of(windows_declarations::list32(folder)), text_of(windows_declarations::list16(folder)), text_of(folder / "declared32.txt"));
}

WindowsLibraries WindowsLibraries::parse(string_view list, string_view list16, string_view declared32) {
    WindowsLibraries out;
    const windows_declarations::Declarations read = windows_declarations::parse(list);
    for (const string_view line : text::lines(list)) {
        if (!line.starts_with("F\t")) continue;
        const std::vector<string_view> cells = text::split(line, '\t');
        if (cells.size() < 7 || cells[6].empty()) continue;
        // (the line's own parameters: two DLLs may have a function of one name, each with its own)
        ImportedFunction f{string(cells[1]), 0, cells[3] != "cdecl"};
        for (std::size_t type = 8; type < cells.size(); type += 2) f.argument_bytes += cells[type] == "..." ? 0 : bytes_of(cells[type], read);
        out.by_dll_[text::lower(cells[6])].push_back(std::move(f));
    }
    for (auto& [dll, functions] : out.by_dll_) {
        std::ranges::sort(functions, {}, &ImportedFunction::name);
        const auto [first, last] = std::ranges::unique(functions, {}, &ImportedFunction::name);
        functions.erase(first, last);
    }
    for (const string_view line : text::lines(list16)) {
        const std::vector<string_view> cells = text::split(line, '\t');
        std::optional<NumberedFunction> f;
        if (cells[0] == "F" && cells.size() > 6 && !cells[6].empty()) {
            f = numbered(cells[3] == "cdecl" ? "_" + string(cells[1]) : text::upper(cells[1]), cells[6]);
        } else if (cells[0] == "X" && cells.size() > 2) {
            f = numbered(string(cells[1]), cells[2]);
        }
        if (f) out.by_module_[text::lower(f->module)].push_back(*f);
    }
    // (rows Y and G of symbols/windows_headers)
    for (const string_view line : text::lines(declared32)) {
        const std::vector<string_view> cells = text::split(line, '\t');
        if (cells[0] == "Y" && cells.size() > 4) out.identifiers_.push_back({"IID_" + string(cells[1]), string(cells[4])});
        if (cells[0] == "G" && cells.size() > 3) out.identifiers_.push_back({string(cells[1]), string(cells[3])});
    }
    return out;
}

string WindowsLibraries::dll_of(string_view library) const {
    const string stem = stem_of(library);
    for (const string_view extension : {".dll", ".drv"})
        if (by_dll_.contains(stem + string(extension))) return stem + string(extension);
    return {};
}

std::vector<ImportedFunction> WindowsLibraries::functions(string_view library) const {
    const auto at = by_dll_.find(dll_of(library));
    return at == by_dll_.end() ? std::vector<ImportedFunction>() : at->second;
}

std::vector<NumberedFunction> WindowsLibraries::functions16(string_view library) const {
    const string stem = stem_of(library);
    const std::vector<string> modules = stem == "libw" ? std::vector<string>{"kernel", "user", "gdi", "keyboard", "sound"} : std::vector<string>{stem};
    std::vector<NumberedFunction> out;
    for (const string& module : modules)
        if (const auto at = by_module_.find(module); at != by_module_.end()) out.insert(out.end(), at->second.begin(), at->second.end());
    return out;
}

std::vector<Identifier> WindowsLibraries::identifiers(string_view library) const { return stem_of(library) == "uuid" ? identifiers_ : std::vector<Identifier>(); }

}  // namespace cb::symbols::windows_libraries
