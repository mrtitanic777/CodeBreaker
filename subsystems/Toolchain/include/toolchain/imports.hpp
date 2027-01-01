// toolchain/imports.hpp -- how a module's imports are linked, so that calls reach the same DLL functions the original calls.
//
//     ImportMaps imports(read_imports);                           // each retail module's imports, read once
//     auto map = imports.of("retail.dll");                        // {C name -> the DLL that exports it}
//     std::string lines = import_lines(externs_of_object, wanted_names, *map, imports);
//
// A rebuilt body must call the retail module's imported functions THROUGH AN IMPORT, not through a local
// stand-in. The oracle records an external call when execution lands on an import; a local
// `int HeapAlloc(){return 0;}` is invisible to it. With stand-ins the rebuilt side never called anything, so any
// body whose retail path reached an API could not match -- most of the code that matters.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace cb::toolchain {

// One entry of a PE import table: the DLL's file name and the symbol ("#12" for an import by ordinal).
struct ImportedName {
    std::string dll;
    std::string name;
};

// {C name -> the DLL (upper case, no extension) that exports it}: lookup only.
using ImportMap = std::unordered_map<std::string, std::string>;

// A function that reads a PE module's import table; it may throw (the module is not a readable PE), which
// gives an empty map.
using ImportReader = std::function<std::vector<ImportedName>(const std::filesystem::path& module)>;

// The import maps of the retail modules a process builds against, each read once. Safe to use from the threads
// that compile in parallel.
class ImportMaps {
public:
    explicit ImportMaps(ImportReader reader) : reader_(std::move(reader)) {}

    // {C name: DLL} for the functions a retail PE imports by name (the first DLL wins). An export with a stdcall
    // decoration (`_AtqReadFile@16`, INFOCOMM's) or a C++ one (`?QueryStrA@STR@@QBEPADXZ`) is under its C
    // spelling, the one the decompiler writes (`_AtqReadFile_16`, `_QueryStrA_STR__QBEPADXZ`), and links to the
    // decorated name (export_name()): left out, the call was linked to nothing and went to the next instruction.
    std::shared_ptr<const ImportMap> of(const std::filesystem::path& module);

    // The name the DLL exports `c_name` by, where it differs from the C name; `c_name` itself otherwise.
    std::string export_name(const std::string& c_name) const;

private:
    ImportReader reader_;
    mutable std::mutex lock_;   // compiles run on threads: the two tables below are shared
    std::map<std::filesystem::path, std::shared_ptr<const ImportMap>> maps_;
    std::unordered_map<std::string, std::string> export_names_;
};

// An import the original makes by number, as the decompiler's tables hold it.
struct NumberedImport {
    std::string dll;
    std::uint32_t number = 0;
    std::optional<std::uint32_t> argument_bytes;   // bytes of arguments the callee removes
};

// The linker's `import` directives binding each wanted name's decorated symbol to DLL.name -- or to DLL.number for one
// the original imports by number (`numbered`). `externs` are the external symbols of the compiled object (the
// OMF reader's answer), `wanted` the names to bind, in any order: the lines come out in name order.
std::string import_lines(std::span<const std::string> externs, std::span<const std::string> wanted, const ImportMap& imports,
                         const ImportMaps& names, const std::unordered_map<std::string, NumberedImport>* numbered = nullptr);

}  // namespace cb::toolchain
