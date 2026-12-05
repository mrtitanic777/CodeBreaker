// formats/upx_command.hpp -- the `unpack` command's work: a program packed by UPX, listed or taken out (formats/upx.hpp).
//
//     codebreaker unpack list FILE | unpack [extract] FILE [OUT]
//
// extract writes the unpacked program into OUT (FILE.d by default) under its own name. `argv` are the words after `unpack`; the return is the exit code.
#pragma once

#include <span>
#include <string>

namespace cb::formats::upx {

int run_command(std::span<const std::string> argv);

}  // namespace cb::formats::upx
