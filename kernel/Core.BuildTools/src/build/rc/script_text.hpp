// A resource script made fit for the preprocessor of C, which it goes through first. What a script has and C has not is written so that it comes
// out of there unharmed: texts with "" and over several lines, comments behind a semicolon, RCINCLUDE.
#pragma once

#include <string>
#include <string_view>

namespace cb::build::rc {

// What stands inside a text for a character that C would take for something else.
namespace hidden {
inline constexpr char kQuote = '\x01', kBackslash = '\x02', kLineEnd = '\x03', kQuestion = '\x04';
}

// A script, or a file it includes. Its lines keep their numbers.
std::string script_for_c(std::string_view text);

// A header of C: only its directives count for a resource script; the other lines become empty.
std::string header_for_c(std::string_view text);

// Whether the file is such a header: Microsoft's RC goes by the ending, .h or .c.
bool is_header(std::string_view path);

}  // namespace cb::build::rc
