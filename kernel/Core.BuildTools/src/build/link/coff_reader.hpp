// Object files of Microsoft's compilers for 32 bits (COFF).
#pragma once

#include <string>

#include "build/link/object_module.hpp"
#include "core/bytes.hpp"

namespace cb::build::linking {

bool is_coff(ByteView file);
// The same in a library, where an object that has nothing of a machine may name none (OLDNAMES.LIB of Visual C++).
bool is_coff_member(ByteView member);
// `name`: as the link names the file, or the library it was in.
ObjectModule read_coff(ByteView file, const std::string& name);
// What an object says to the linker (its section .drectve): -defaultlib:LIBC -export:_f
void read_words_for_linker(std::string_view text, ObjectModule& module);

}  // namespace cb::build::linking
