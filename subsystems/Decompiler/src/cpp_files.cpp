// decompile/cpp_files.cpp -- a recovered C++ program as a header and a source file a class (see cpp_files.hpp).
#include "decompile/cpp_files.hpp"

#include <cctype>
#include <map>
#include <set>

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

}  // namespace

std::vector<std::pair<std::string, std::string>> by_class(std::string_view text, const Layout& layout, const std::string& stem) {
    if (layout.classes.empty()) return {};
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
    return out;
}

}  // namespace cb::decompile::cpp_files
