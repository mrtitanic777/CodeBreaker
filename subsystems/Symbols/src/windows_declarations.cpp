// symbols/windows_declarations.cpp -- reading and writing the list of Windows' declarations (see windows_declarations.hpp).
#include "symbols/windows_declarations.hpp"

#include <format>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <utility>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::symbols::windows_declarations {
namespace {

using std::string;
using std::string_view;

// One line's cells, taken from the left.
class Cells {
public:
    Cells(string_view line, std::size_t number) : cells_(text::split(line, '\t')), number_(number) {}

    bool more() const { return at_ < cells_.size(); }
    string_view next() {
        if (!more()) fail("a cell is missing");
        return cells_[at_++];
    }
    string text() { return string(next()); }
    template <class Number>
    Number number() {
        const string_view cell = next();
        const std::optional<Number> value = text::parse_int<Number>(cell, 10);
        if (!value) fail(std::format("'{}' is no number", cell));
        return *value;
    }
    [[noreturn]] void fail(const string& what) const { throw FormatError("windows declarations", number_, what); }

private:
    std::vector<string_view> cells_;
    std::size_t at_ = 0;
    std::size_t number_;
};

// (the DLLs a function's name was read with: two of them may each have their own of one name, NetShareEnum of netapi32.dll and of svrapi.dll)
using Dlls = std::map<string, std::set<string>, std::less<>>;

void read_function(Cells& line, Declarations& out, Dlls& dlls) {
    string name = line.text();
    prototypes::Prototype p;
    p.returns = line.text();
    p.convention = line.text();
    p.marker = line.text();
    p.header = line.text();
    string dll = line.text();
    line.next();   // the note
    while (line.more()) {
        prototypes::Parameter parameter;
        parameter.type = line.text();
        parameter.name = line.text();
        p.parameters.push_back(std::move(parameter));
    }
    if (!dlls[name].insert(std::move(dll)).second) line.fail("a function twice");
    out.functions.try_emplace(std::move(name), std::move(p));   // (the first one is what the name means)
}

void read_structure(Cells& line, Declarations& out) {
    string name = line.text();
    std::optional<sdk_structs::Layout> layout;
    const string_view size = line.next();
    if (size != "-") {
        const auto bytes = text::parse_int<std::uint32_t>(size, 10);
        if (!bytes) line.fail("a structure without a size");
        layout.emplace();
        layout->size = *bytes;
        layout->alignment = line.number<std::uint32_t>();
        while (line.more()) {
            sdk_structs::Field f;
            f.offset = line.number<std::uint32_t>();
            f.size = line.number<std::uint32_t>();
            f.pointer = line.next() == "p";
            f.name = line.text();
            f.ctype = line.text();
            layout->fields.push_back(std::move(f));
        }
    }
    if (!out.structures.structs.try_emplace(std::move(name), std::move(layout)).second) line.fail("a structure twice");
}

void read_declared(Cells& line, Declarations& out) {
    DeclaredStructure s;
    s.name = line.text();
    while (line.more()) {
        DeclaredField f;
        f.type = line.text();
        f.name = line.text();
        f.count = line.number<int>();
        s.fields.push_back(std::move(f));
    }
    out.declared.push_back(std::move(s));
}

}  // namespace

std::filesystem::path list32(const std::filesystem::path& folder) { return folder / "windows32.txt"; }
std::filesystem::path list16(const std::filesystem::path& folder) { return folder / "windows16.txt"; }

Declarations parse(string_view text) {
    Declarations out;
    Dlls dlls;
    std::size_t number = 0;
    for (string_view raw : text::split(text, '\n')) {
        ++number;
        if (raw.ends_with('\r')) raw.remove_suffix(1);   // (a checkout with Windows' line ends)
        if (raw.empty()) continue;
        Cells line(raw, number);
        const string_view kind = line.next();
        if (kind == "F") {
            read_function(line, out, dlls);
        } else if (kind == "X") {
            line.next();   // (both for symbols/windows_libraries)
            line.next();
        } else if (kind == "W") {
            string name = line.text();
            out.wide_types.insert_or_assign(std::move(name), line.number<int>());
            line.next();   // the header
        } else if (kind == "S") {
            read_structure(line, out);
        } else if (kind == "D") {
            read_declared(line, out);
        } else if (kind == "P") {
            string name = line.text();
            out.structures.pointers.insert_or_assign(std::move(name), line.text());
        } else if (kind == "C") {
            Constant c;
            c.name = line.text();
            c.value = line.number<std::uint32_t>();
            c.header = line.text();
            if (line.more()) {
                if (line.next() != "later") line.fail("a constant's last word is 'later'");
                c.later = true;
            }
            out.constants.push_back(std::move(c));
        } else {
            line.fail(std::format("an entry of the kind '{}'", kind));
        }
    }
    return out;
}

Declarations read(const std::filesystem::path& file) {
    if (!fs::is_file(file)) return {};
    return parse(fs::read_text(file));
}

string write(const Declarations& list) {
    string out;
    for (const auto& [name, p] : list.functions) {
        out += std::format("F\t{}\t{}\t{}\t{}\t{}\t\t", name, p.returns, p.convention, p.marker, p.header);
        for (const prototypes::Parameter& a : p.parameters) out += std::format("\t{}\t{}", a.type, a.name);
        out += '\n';
    }
    for (const auto& [name, bytes] : list.wide_types) out += std::format("W\t{}\t{}\t\n", name, bytes);
    for (const auto& [name, layout] : list.structures.structs) {
        out += std::format("S\t{}\t", name);
        if (layout) {
            out += std::format("{}\t{}", layout->size, layout->alignment);
            for (const sdk_structs::Field& f : layout->fields) out += std::format("\t{}\t{}\t{}\t{}\t{}", f.offset, f.size, f.pointer ? "p" : "-", f.name, f.ctype);
        } else {
            out += '-';
        }
        out += '\n';
    }
    for (const DeclaredStructure& s : list.declared) {
        out += "D\t" + s.name;
        for (const DeclaredField& f : s.fields) out += std::format("\t{}\t{}\t{}", f.type, f.name, f.count);
        out += '\n';
    }
    for (const auto& [name, structure] : list.structures.pointers) out += std::format("P\t{}\t{}\n", name, structure);
    for (const Constant& c : list.constants) out += std::format("C\t{}\t{}\t{}{}\n", c.name, c.value, c.header, c.later ? "\tlater" : "");
    return out;
}

}  // namespace cb::symbols::windows_declarations
