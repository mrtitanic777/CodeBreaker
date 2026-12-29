// build/own_resources.hpp -- CodeBreaker's own compiler for the resource scripts (.rc) of 16-bit modules, as build/resources writes them.
//
//     own_resources::Compiled made = own_resources::compile(script, [&](const std::string& name) { return file_beside_the_script(name); });
//     if (made.res) ...           // a .res in Microsoft's 16-bit layout, which the linker takes
//     else ... made.log           // "(12): Error! ...", one line
//
// What it reads: a name (a number or a quoted text), the kind, the memory words, and what belongs to the kind --
//
//     ICON, CURSOR, BITMAP, FONT     a file
//     DIALOG                         STYLE, CAPTION, MENU, CLASS, FONT and CONTROL statements
//     MENU, ACCELERATORS             POPUP and MENUITEM; keys
//     STRINGTABLE                    numbers with their texts
//     a number or a quoted text      a kind of the module's own: a file's bytes as they are
//
// and comments. There is no preprocessor. Another statement -- VERSIONINFO, a dialog's PUSHBUTTON ... -- is an error of its line, never left out.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "core/bytes.hpp"

namespace cb::build::own_resources {

struct Compiled {
    std::optional<Bytes> res;
    std::string log;
};

// `read` gives a file that the script names, nullopt when it is not there.
Compiled compile(std::string_view script, const std::function<std::optional<Bytes>(const std::string& name)>& read);

}  // namespace cb::build::own_resources
