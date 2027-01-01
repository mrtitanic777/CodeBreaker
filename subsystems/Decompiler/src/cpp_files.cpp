// decompile/cpp_files.cpp -- a recovered C++ program as a header and a source file a class (see cpp_files.hpp).
#include "decompile/cpp_files.hpp"

#include <cctype>
#include <format>
#include <map>
#include <set>

#include "core/env.hpp"
#include "core/text.hpp"

namespace cb::decompile::cpp_files {
namespace {

// A class's file name: its leaf (Sexy::Widget -> Widget), or, where two classes or one of the program's own files share it (Windows
// does not tell case apart), the whole name (Sexy_Widget).
std::string file_word(std::string_view s) {
    std::string out;
    for (const char c : s) out += (std::isalnum(static_cast<unsigned char>(c)) || c == '_') ? c : '_';
    return out;
}

std::string leaf_of(const std::string& qname) {
    const std::size_t cut = qname.rfind("::");
    return cut == std::string::npos ? qname : qname.substr(cut + 2);
}

// A global's definition, `extern "C" T g = v;` or `static T g = v;`, as the header's declaration and the definition the data file holds.
std::pair<std::string, std::string> declared_and_defined(std::string_view line) {
    std::string def(line);
    if (def.starts_with("static ")) def.erase(0, 7);   // (declared extern in the header: one variable for every file)
    std::string decl = def;
    if (const std::size_t eq = decl.find(" = "); eq != std::string::npos) decl.erase(eq);
    else if (decl.ends_with(";")) decl.pop_back();
    if (!decl.starts_with("extern ")) decl = "extern " + decl;
    return {decl + ";", def};
}

// The program's data block as an assembly file that names the places in it. "#define g46e0 (*(T *)((unsigned char *)program_data + 0x10))" and
// "#define data_46e0 ((unsigned char *)program_data + 0x10)" are variables of their own then, where the block has them.
struct NamedBlock {
    static constexpr std::string_view kInBlock = "((unsigned char *)", kPlus = " + 0x";
    std::string name;
    std::vector<std::uint32_t> words;
    std::size_t size = 0;                                  // in bytes
    std::map<std::size_t, std::vector<std::string>> at;    // offset -> the names there
    std::set<std::string> elsewhere;                       // (the objects and variables a source file defines)

    // the block's definition, "extern "C" unsigned int program_data[N] = {0x1,...};"; false: the line is something else
    bool defined(std::string_view line) {
        const std::size_t bracket = line.find('['), open = line.find("] = {"), close = line.rfind("};");
        if (!name.empty() || bracket == std::string_view::npos || open == std::string_view::npos || close == std::string_view::npos || close < open) return false;
        if (!line.substr(0, bracket).ends_with(" program_data")) return false;
        const auto count = text::parse_int<std::size_t>(line.substr(bracket + 1, open - bracket - 1), 10);
        if (!count) return false;
        for (std::string_view word : text::split(line.substr(open + 5, close - open - 5), ',')) {
            if (word.starts_with("0x")) word.remove_prefix(2);
            words.push_back(text::parse_int<std::uint32_t>(word, 16).value_or(0));
        }
        size = *count * 4;
        name = "program_data";
        return true;
    }

    // the declaration that takes a #define's place; empty: the line is no place in the block
    std::string declared(std::string_view line) {
        constexpr std::size_t kDefine = 8;   // ("#define ")
        const std::size_t space = line.find(' ', kDefine), in = line.find(std::string(kInBlock) + name + std::string(kPlus));
        if (name.empty() || space == std::string_view::npos || in == std::string_view::npos) return {};
        const std::size_t digits = in + kInBlock.size() + name.size() + kPlus.size();
        const auto offset = text::parse_int<std::size_t>(line.substr(digits, line.find(')', digits) - digits), 16);
        if (!offset || *offset >= size) return {};
        const std::string word(line.substr(kDefine, space - kDefine));
        constexpr std::string_view kObject = "(*(", kPointer = " *)";
        const std::size_t type = space + 1 + kObject.size();
        std::string declaration;
        if (in == space + 1) declaration = "unsigned char " + word + "[]";
        else if (line.substr(space + 1).starts_with(kObject) && line.substr(0, in).ends_with(kPointer)) declaration = std::string(line.substr(type, in - kPointer.size() - type)) + " " + word;
        else return {};
        if (!elsewhere.contains(word)) at[*offset].push_back(word);
        return "extern \"C\" " + declaration + ";";
    }

    std::string assembly(const std::string& file) const {
        std::string out = "; " + file + " -- the program's data, with the values it starts with and the names of the places in it.\n        .386\n        .model flat\n\n";
        for (const auto& [offset, names] : at)
            for (const std::string& n : names) out += "        PUBLIC  _" + n + "\n";
        out += "        PUBLIC  _" + name + "\n\n        .data\n_" + name + " LABEL DWORD\n";
        constexpr std::size_t kOnALine = 8;
        std::size_t here = 0;
        const auto until = [&](std::size_t end) {
            while (here < end) {
                if (here / 4 >= words.size()) {   // (the image gives no more: zeros)
                    out += std::format("        DB      {} DUP (0)\n", end - here);
                    here = end;
                } else if (here % 4 == 0 && end - here >= 4) {
                    std::string list;
                    for (std::size_t k = 0; k < kOnALine && here + 4 <= end && here / 4 < words.size(); ++k, here += 4) list += std::format("{}0{:x}h", k != 0 ? "," : "", words[here / 4]);
                    out += "        DD      " + list + "\n";
                } else {
                    out += std::format("        DB      0{:x}h\n", words[here / 4] >> (8 * (here % 4)) & 0xFF);
                    ++here;
                }
            }
        };
        for (const auto& [offset, names] : at) {
            until(offset);
            for (const std::string& n : names) out += "_" + n + " LABEL BYTE\n";
        }
        until(size);
        return out + "        END\n";
    }
};

}  // namespace

std::vector<std::pair<std::string, std::string>> by_class(std::string_view text, const Layout& layout, const std::string& stem, std::optional<bool> data_in_assembly) {
    if (layout.classes.empty()) return {};
    const bool name_data = data_in_assembly.value_or(env::flag("CB_CPP_BEFORE_1998"));
    NamedBlock block;
    constexpr std::string_view kObject = "object ";
    for (const auto& b : layout.bodies)
        if (b.name.starts_with(kObject)) block.elsewhere.insert(b.name.substr(kObject.size()));
    std::vector<std::string_view> lines;
    for (std::size_t from = 0; from <= text.size();) {
        const std::size_t nl = text.find('\n', from);
        if (nl == std::string_view::npos) {
            if (from < text.size()) lines.push_back(text.substr(from));
            break;
        }
        lines.push_back(text.substr(from, nl - from));
        from = nl + 1;
    }
    const auto at = [&](std::size_t n) { return n >= 1 && n <= lines.size() ? lines[n - 1] : std::string_view{}; };

    // each class's file
    std::set<std::string> taken = {text::lower(stem), text::lower(stem + "_data")};
    std::map<std::string, std::size_t> leaves;   // a leaf: how many classes have it
    // (a class known only by its methods' addresses, `Class_0084A0`, has no file of its own: it is written with the program's functions)
    const auto unnamed = [](const std::string& name) { return name.size() == 12 && name.starts_with("Class_") && name.find_first_not_of("0123456789ABCDEF", 6) == std::string::npos; };
    for (const auto& c : layout.classes) ++leaves[text::lower(file_word(leaf_of(c.name)))];
    std::map<std::string, std::string> file_of;   // qname -> file (without extension)
    std::map<std::string, std::string> by_leaf;   // a leaf only one class has -> its file (Widget__Draw is the Widget's)
    for (const auto& c : layout.classes) {
        if (unnamed(c.name)) continue;
        const std::string leaf = file_word(leaf_of(c.name));
        std::string file = leaves[text::lower(leaf)] == 1 ? leaf : file_word(text::replace_all(c.name, "::", "_"));
        while (taken.contains(text::lower(file))) file += "_";
        taken.insert(text::lower(file));
        file_of[c.name] = file;
        if (leaves[text::lower(leaf)] == 1) by_leaf[leaf_of(c.name)] = file;
    }

    std::size_t first_body = layout.bodies.empty() ? lines.size() + 1 : layout.bodies.front().first;
    while (first_body > 1 && first_body <= lines.size() && (at(first_body - 1).starts_with("//") || at(first_body - 1).starts_with("/*")))
        --first_body;   // (the comment over the first function is that function's)
    std::map<std::size_t, const translate::cpp17tree::native::Span*> class_at;
    for (const auto& c : layout.classes)
        if (!unnamed(c.name)) class_at[c.first] = &c;

    // the header everything reads; the classes' headers; the globals' definitions
    std::string header = "#pragma once\n// " + stem + ".h -- what every file of the program reads: the helpers, the declarations, each class's header where it stands.\n";
    std::string data = "// " + stem + "_data.cpp -- the program's globals, with the values it starts with.\n#include \"" + stem + ".h\"\n\n";
    std::vector<std::pair<std::string, std::string>> files;
    for (std::size_t n = 1; n < first_body && n <= lines.size(); ++n) {
        if (const auto c = class_at.find(n); c != class_at.end() && c->second->last >= n) {
            const std::string& file = file_of[c->second->name];
            std::string body = "#pragma once\n// " + file + ".h -- class " + c->second->name + " (" + stem + ".h includes it after what it uses).\n";
            for (std::size_t k = n; k <= c->second->last; ++k) (body += at(k)) += '\n';
            files.emplace_back(file + ".h", std::move(body));
            header += "#include \"" + file + ".h\"\n";
            n = c->second->last;
            continue;
        }
        if (layout.globals_first != 0 && n >= layout.globals_first && n <= layout.globals_last) {
            if (name_data && block.defined(at(n))) {
                header += declared_and_defined(at(n)).first + "\n";
                continue;
            }
            if (const std::string own = at(n).starts_with("#define ") ? block.declared(at(n)) : std::string(); !own.empty()) {
                header += own + "\n";
                continue;
            }
            if (at(n).starts_with("#define ")) {   // (a global that is a place in the program's data block: its name, in the header alone)
                (header += at(n)) += '\n';
                continue;
            }
            const auto [decl, def] = declared_and_defined(at(n));
            header += decl + "\n";
            data += def + "\n";
            continue;
        }
        (header += at(n)) += '\n';
    }

    // the functions: a member's in its class's file, a free function named for a class (Widget__Draw) there too, every other in <stem>.cpp
    std::map<std::string, std::string> sources;   // file -> text
    std::vector<std::string> order;
    const auto add = [&](const std::string& file, std::size_t from, std::size_t to) {
        auto [it, fresh] = sources.try_emplace(file);
        if (fresh) {
            order.push_back(file);
            it->second = "#include \"" + stem + ".h\"\n";
        }
        for (std::size_t k = from; k <= to; ++k) (it->second += at(k)) += '\n';
    };
    for (std::size_t i = 0; i < layout.bodies.size(); ++i) {
        const auto& b = layout.bodies[i];
        const std::size_t from = i == 0 ? first_body : layout.bodies[i - 1].last + 1;
        std::string file = stem;
        if (const std::size_t cut = b.name.rfind("::"); cut != std::string::npos) {
            if (const auto f = file_of.find(b.name.substr(0, cut)); f != file_of.end()) file = f->second;
        } else if (const std::size_t sep = b.name.find("__"); sep != std::string::npos && sep > 0) {
            if (const auto f = by_leaf.find(b.name.substr(0, sep)); f != by_leaf.end()) file = f->second;
        }
        add(file, from, b.last);
    }
    if (!layout.bodies.empty() && layout.bodies.back().last < lines.size()) add(stem, layout.bodies.back().last + 1, lines.size());

    std::vector<std::pair<std::string, std::string>> out;
    out.emplace_back(stem + ".h", std::move(header));
    for (auto& f : files) out.push_back(std::move(f));
    for (const std::string& file : order) out.emplace_back(file + ".cpp", std::move(sources[file]));
    if (layout.globals_first != 0) out.emplace_back(stem + "_data.cpp", std::move(data));
    if (!block.name.empty()) out.emplace_back(stem + "_data.asm", block.assembly(stem + "_data.asm"));
    return out;
}

}  // namespace cb::decompile::cpp_files
