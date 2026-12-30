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

using symbols::windows_libraries::ImportedFunction;
using symbols::windows_libraries::NumberedFunction;
using symbols::windows_libraries::WindowsLibraries;

std::optional<ImportLibrarySource> windows_import_library(std::string_view library, Processor target) {
    static const WindowsLibraries known = WindowsLibraries::read(symbols::prototypes::HeaderFolders::shipped(config::current().checkout_root()));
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
