// windows_import_library.cpp -- see windows_import_library.hpp.
#include "build/windows_import_library.hpp"

#include <format>
#include <utility>
#include <map>
#include <vector>

#include "base/config.hpp"
#include "symbols/prototypes.hpp"
#include "symbols/windows_libraries.hpp"

namespace cb::build {

using symbols::windows_libraries::Identifier;
using symbols::windows_libraries::ImportedFunction;
using symbols::windows_libraries::NumberedFunction;
using symbols::windows_libraries::WindowsLibraries;

namespace {

// An identifier as C has it: 0000010c-0000-0000-c000-000000000046.
std::string definition_of(const Identifier& id) {
    const std::string& v = id.value;
    std::string bytes;
    for (const std::size_t at : {19, 21, 24, 26, 28, 30, 32, 34}) bytes += std::format("{}0x{}", bytes.empty() ? "" : ", ", v.substr(at, 2));
    return std::format("const struct identifier {} = {{0x{}, 0x{}, 0x{}, {{{}}}}};\n", id.name, v.substr(0, 8), v.substr(9, 4), v.substr(14, 4), bytes);
}

const WindowsLibraries& libraries() {
    static const WindowsLibraries known = WindowsLibraries::read(symbols::prototypes::HeaderFolders::shipped(config::current().checkout_root()));
    return known;
}

}  // namespace

std::vector<WindowsImport> windows_imports32(std::string_view library) {
    std::vector<WindowsImport> out;
    const std::string dll = libraries().dll_of(library);
    if (dll.empty()) return out;
    for (const ImportedFunction& f : libraries().functions(library)) out.push_back({"_" + f.name + (f.is_stdcall ? std::format("@{}", f.argument_bytes) : ""), dll, f.name});
    return out;
}

std::optional<ImportLibrarySource> windows_import_library(std::string_view library, Processor target) {
    const WindowsLibraries& known = libraries();
    ImportLibrarySource out;
    if (target == Processor::i86) {
        std::map<std::string, std::string> by_module;
        for (const NumberedFunction& f : known.functions16(library)) {
            std::string& text = by_module.try_emplace(f.module, std::format("LIBRARY {}\nEXPORTS\n", f.module)).first->second;
            text += std::format("    {} @{}\n", f.symbol, f.number);
        }
        for (auto& [module, text] : by_module) out.definitions.push_back(std::move(text));
        return out.definitions.empty() ? std::nullopt : std::optional(std::move(out));
    }
    if (const std::vector<Identifier> identifiers = known.identifiers(library); !identifiers.empty()) {
        out.c = "struct identifier { unsigned long a; unsigned short b, c; unsigned char d[8]; };\n";
        for (const Identifier& id : identifiers) out.c += definition_of(id);
        return out;
    }
    const std::string dll = known.dll_of(library);
    if (dll.empty()) return std::nullopt;
    std::string& definitions = out.definitions.emplace_back(std::format("LIBRARY \"{}\"\nEXPORTS\n", dll));
    for (const ImportedFunction& f : known.functions(library)) {
        std::string parameters;
        for (int at = 0; at < f.argument_bytes && f.is_stdcall; at += 4) parameters += std::format("{}int a{}", at == 0 ? "" : ", ", at);
        out.c += std::format("int {} {}({}) {{ return 0; }}\n", f.is_stdcall ? "__stdcall" : "__cdecl", f.name, parameters.empty() ? "void" : parameters);
        definitions += "    " + f.name + "\n";
    }
    return out;
}

}  // namespace cb::build
