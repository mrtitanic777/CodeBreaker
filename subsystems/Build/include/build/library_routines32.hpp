// build/library_routines32.hpp -- the routines of Microsoft's C library that a program's 32-bit code calls without its C saying so (build/codegen32): integers
// of 8 bytes, a float made an integer, a large frame, the frames of __try, exceptions of C++. For a link that has no library of Microsoft's; written from what they are to do.
#pragma once

#include <functional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/bytes.hpp"

namespace cb::build {

// What the object with them is to be: for CodeBreaker's linker, or for one that takes Microsoft's of 32 bits.
enum class ObjectForm { Omf, Coff };

// Those of the routines that these objects (OMF) call and none of them holds, with the ones they call themselves. A name that one of the linker's
// directives imports is not missing: the module had it from another (MSVCRT).
std::set<std::string> library_routines32_missing(std::span<const Bytes> objects, std::span<const std::string> lines = {});
// Is the symbol one of those that the compiler calls without its C saying so (__ftol; not _sin)? A program that has the C library in it has a function of that
// name. That one is never compiled from C: the cast in its C is a call of __ftol, which would be itself, and every other function's casts would come to it.
bool is_compilers_routine32(std::string_view symbol);
// Of a module's imports, by the names they have there, those that the compiler calls for a sum or a cast (MSVCRT's _ftol, _CIpow): its C does not name them,
// and a build of it calls them where the module does.
std::vector<std::string> imported_routines32(std::span<const std::string> imports);

// What these call of KERNEL32, by its name there and the one they use: RtlUnwind, _RtlUnwind@16.
struct SystemRoutine {
    std::string name, symbol;
};
std::vector<SystemRoutine> library_routines32_imports(const std::set<std::string>& names);
// ... as directives behind the linker's others, but for names those import already and those the module has itself, being KERNEL32.
void library_routines32_import_lines(const std::set<std::string>& names, std::vector<std::string>& lines, const std::function<bool(const std::string&)>& is_own = {});

// The assembly file with them, for CodeBreaker's assembler.
std::string library_routines32_source(const std::set<std::string>& names, ObjectForm form = ObjectForm::Omf);
// ... and assembled.
Bytes library_routines32_object(const std::set<std::string>& names, ObjectForm form = ObjectForm::Omf);

// For a link of Microsoft's objects of 32 bits that failed: those of the routines that the linker's messages name, with the ones they call themselves.
std::set<std::string> library_routines32_named(std::string_view messages);
// ... and routines as a library (.lib) with a member for each, to be searched behind all others.
Bytes library_routines32_archive(const std::set<std::string>& names);

}  // namespace cb::build
