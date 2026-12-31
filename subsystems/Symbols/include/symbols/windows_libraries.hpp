// symbols/windows_libraries.hpp -- which DLL of Windows has which function, and by what name a program's 32-bit code asks the linker for it.
//
//     const WindowsLibraries libraries = WindowsLibraries::read(folder);     config/knowledge/windows/declarations
//     libraries.functions("kernel32.lib")                                    {"CreateFileA", "_CreateFileA@28"}, ...
//     libraries.functions16("libw.lib")                                      {"GETVERSION", "KERNEL", 3}, ...
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace cb::symbols::windows_libraries {

struct ImportedFunction {
    std::string name;        // as the DLL exports it
    int argument_bytes = 0;
    bool is_stdcall = true;  // else cdecl
    std::string symbol() const;
    friend bool operator==(const ImportedFunction&, const ImportedFunction&) = default;
};

// ... and in 16 bits: a program gives Windows the number.
struct NumberedFunction {
    std::string symbol;      // as an object asks for it
    std::string module;
    int number = 0;
    friend bool operator==(const NumberedFunction&, const NumberedFunction&) = default;
};

// The 16 bytes that name an interface or a class of OLE (uuid.lib has them).
struct Identifier {
    std::string name;    // IID_IUnknown
    std::string value;   // 00000000-0000-0000-c000-000000000046
    friend bool operator==(const Identifier&, const Identifier&) = default;
};

class WindowsLibraries {
public:
    // The lists of a folder; without them there is no library.
    static WindowsLibraries read(const std::filesystem::path& folder);
    // The same from the list's text (symbols/windows_declarations has its form).
    static WindowsLibraries parse(std::string_view list32, std::string_view list16 = {}, std::string_view declared32 = {});

    // The file the import library's functions are in: kernel32.lib has those of kernel32.dll, winspool.lib those of winspool.drv; "" when the list knows none.
    std::string dll_of(std::string_view library) const;
    // Those functions, by name.
    std::vector<ImportedFunction> functions(std::string_view library) const;
    // A 16-bit library's, module by module: libw.lib has those of KERNEL, USER, GDI, KEYBOARD and SOUND, any other those of the module of its name.
    std::vector<NumberedFunction> functions16(std::string_view library) const;
    // The identifiers of a library: uuid.lib's, none of any other.
    std::vector<Identifier> identifiers(std::string_view library) const;

private:
    std::map<std::string, std::vector<ImportedFunction>, std::less<>> by_dll_;
    std::map<std::string, std::vector<NumberedFunction>, std::less<>> by_module_;
    std::vector<Identifier> identifiers_;
};

}  // namespace cb::symbols::windows_libraries
