// decompile/rust_files.cpp -- a program that was written in Rust, as Rust (see rust_files.hpp).

#include "decompile/rust_files.hpp"

#include <format>
#include <set>

#include "core/text.hpp"

namespace cb::decompile::rust_files {

namespace {

namespace places = formats::rust_places;
namespace native = translate::rust_crate;

constexpr std::string_view kUnplaced = "unplaced.rs";

// A file's path as the name of its module: "crates/calc/src/parser.rs" -> crates_calc_src_parser.
std::string rf_module(std::string_view path) {
    if (path.ends_with(".rs")) path.remove_suffix(3);
    std::string out;
    for (const char c : path) out += std::isalnum(static_cast<unsigned char>(c)) != 0 ? c : '_';
    if (out.empty() || std::isdigit(static_cast<unsigned char>(out[0])) != 0) out.insert(out.begin(), '_');
    return out;
}

// Where in its file a function's code says it is: "lines 212, 230-231".
std::string rf_lines(const places::Source& source) {
    std::set<std::uint32_t> lines;
    for (const places::Place& p : source.places) lines.insert(p.line);
    std::string out;
    for (auto it = lines.begin(); it != lines.end();) {
        const std::uint32_t first = *it;
        std::uint32_t last = first;
        for (++it; it != lines.end() && *it == last + 1; ++it) last = *it;
        out += (out.empty() ? "" : ", ") + (first == last ? std::to_string(first) : std::format("{}-{}", first, last));
    }
    return (lines.size() == 1 ? "line " : "lines ") + out;
}

std::string rf_commented(std::string_view text) {
    std::string out;
    for (const std::string_view line : text::lines(text)) out += line.empty() ? "//\n" : "// " + std::string(line) + "\n";
    return out;
}

}  // namespace

Source source(const Given& given) {
    Source made;
    const std::uint64_t base = given.image->header().image_base;
    std::set<std::uint32_t> starts;
    native::Trees functions;
    for (const std::string& n : *given.order) {
        if (const auto at = given.addresses->find(n); at != given.addresses->end()) starts.insert(static_cast<std::uint32_t>(at->second - base));
        const auto tree = given.trees->find(n);
        functions.emplace_back(n, tree != given.trees->end() ? tree->second : nullptr);
    }
    const std::map<std::uint32_t, places::Source> files = places::files_of(*given.image, *given.places, starts);

    native::Options options;
    options.data = [&](std::uint64_t address, std::size_t bytes) -> std::optional<std::string> {
        if (address < base) return std::nullopt;
        const auto view = given.image->read_rva(address - base, bytes);
        if (!view) return std::nullopt;
        return std::string(reinterpret_cast<const char*>(view->data()), view->size());
    };
    std::map<std::uint64_t, const places::Place*> at_address;
    for (const places::Place& p : *given.places) at_address.emplace(p.address, &p);
    options.note = [&](std::uint64_t address) {
        const auto it = at_address.find(address);
        return it == at_address.end() ? std::string() : std::format("{}:{}:{}", places::path_of(it->second->file), it->second->line, it->second->column);
    };
    const native::Crate crate = given.write(*given.arena, functions, options);

    std::map<std::string, std::string> bodies;
    std::map<std::string, std::string> original;   // (the file as the compiler was given it, where its path here is another)
    for (const native::Function& f : crate.functions) {
        std::string path(kUnplaced), note;
        if (const auto at = given.addresses->find(f.name); at != given.addresses->end()) {
            note = std::format("// at 0x{:x}", at->second);
            if (const auto file = files.find(static_cast<std::uint32_t>(at->second - base)); file != files.end()) {
                path = places::path_of(file->second.file);
                if (path != file->second.file) original[path] = file->second.file;
                note += "; " + rf_lines(file->second);
                ++made.placed;
            }
            note += "\n";
        }
        std::string& body = bodies[path];
        body += "\n" + note;
        if (!f.text.empty()) {
            body += f.text;
            ++made.written;
        } else {
            made.left.push_back(f.name + ": " + f.why);
            body += "// " + f.name + " is not written as Rust: " + f.why + ". As C:\n";
            if (const std::string* c = given.texts->find(f.name)) body += rf_commented(text::trim(*c));
        }
    }

    const std::string head = std::format(
        "// {}.rs -- decompiled by CodeBreaker; not built, not judged.\n"
        "// {} of {} functions are Rust; {} of them name the file they were written in. The program keeps no names of its functions.\n"
        "#![allow(dead_code, deref_nullptr, non_camel_case_types, non_snake_case, non_upper_case_globals, static_mut_refs, unused)]\n"
        "#![allow(clippy::all)]\n\n",
        given.name, made.written, crate.functions.size(), made.placed);
    std::string outside, inside;
    std::set<std::string> taken;
    for (const auto& [path, body] : bodies) {
        std::string module = rf_module(path);
        while (!taken.insert(module).second) module += "_";
        const auto was = original.find(path);
        const std::string from = was != original.end() ? "// " + was->second + "\n" : path == kUnplaced ? "// the functions whose code names no source file\n" : "// " + path + "\n";
        outside += std::format("#[path = \"{}\"]\npub mod {};\npub use {}::*;\n", path, module, module);
        inside += std::format("\npub mod {} {{\n{}use crate::*;\n{}}}\npub use {}::*;\n", module, from, body, module);
        made.files.emplace_back(path, from + "use crate::*;\n" + body);
    }
    made.files.insert(made.files.begin(), {given.name + ".rs", head + outside + "\n" + crate.shared});
    made.text = head + crate.shared + inside;
    return made;
}

}  // namespace cb::decompile::rust_files
