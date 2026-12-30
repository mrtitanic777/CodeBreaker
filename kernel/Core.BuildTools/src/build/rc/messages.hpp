// What is wrong with a script, in the words and numbers of Microsoft's two resource compilers.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace cb::build::rc {

enum class Say : std::uint8_t {
    InvalidDirective, TextTooLong, TextWithoutEnd, UndefinedWord,
    MismatchedParentheses, BeginInStrings, BeginInKeys, CommandNumber, DialogNumber, ControlType, BeginInDialog, EndInDialog, ControlClass, ControlText, ControlId,
    PointSize, FaceName, DialogTitle, DialogClass, BeginInMenu, MenuKind, EndInMenu, EmptyMenu, MenuId, MenuText, VersionWords, VersionNumber, BeginInVersion, VersionKey,
    VersionStatement, VersionValue, BeginInData, FileNotFound, FontName, LanguageNumber, StringNumber, StringText, StringTwice, ControlCharacter, ControlCharacterRange,
    InvalidKey, KeyExpected, KeyComma, KeyKind, KeyKindMissing, DataValue, VersionField, TooLarge, ImageFormat, ReadError, BitmapFormat, BitmapHeader, NumberExpected, MenuParameter,
    MenuString, MenuBegin,
    KeyWithoutVirtual, KeyNotVirtual, ControlTwice, FontTwice,      // warnings
    Preprocessor,                                                   // `argument` is all of it
};

struct Place {
    std::string file;
    std::size_t line = 0;
};

// A fault that ends the compilation.
struct Fault {
    Place at;
    Say what;
    std::string argument;
};

// `X.RC(3) : error RW2002: ...` or, in 32 bits, `X.RC (3) : error RC2121 : ...`.
std::string text_of(const Fault& fault, bool is_32);

}  // namespace cb::build::rc
