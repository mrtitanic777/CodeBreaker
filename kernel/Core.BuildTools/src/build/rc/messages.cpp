#include "build/rc/messages.hpp"

#include <format>
#include <string_view>

namespace cb::build::rc {
namespace {

struct Message {
    int number_16;
    std::string_view text_16;
    int number_32;
    std::string_view text_32;
};

// (where 1.52c's RC has no such message, because it does not know the statement, it gets the nearest)
Message message(Say what) {
    switch (what) {
    case Say::InvalidDirective: return {2001, "Invalid directive in preprocessed RC file", 2101, "invalid directive in preprocessed RC file"};
    case Say::TextTooLong: return {2001, "string literal too long", 2102, "string literal too long"};
    case Say::TextWithoutEnd: return {2001, "unexpected end of file in string literal", 2103, "unexpected end of file in string literal"};
    case Say::UndefinedWord: return {2001, "undefined keyword or key name: {}", 2104, "undefined keyword or key name: {}"};
    case Say::MismatchedParentheses: return {2002, "Mismatched parentheses", 1013, "mismatched parentheses"};
    case Say::BeginInStrings: return {2002, "BEGIN expected in String Table", 2105, "BEGIN expected in string table"};
    case Say::BeginInKeys: return {2002, "BEGIN expected in Accelerator Table", 2106, "BEGIN expected in accelerator table"};
    case Say::CommandNumber: return {2002, "Expected numeric command value", 2107, "expected numeric command value"};
    case Say::DialogNumber: return {2002, "Expected Numerical Dialog constant", 2108, "expected numerical dialog constant"};
    case Say::ControlType: return {2002, "Invalid Control type", 2111, "invalid control type"};
    case Say::BeginInDialog: return {2002, "BEGIN expected in dialog", 2112, "BEGIN expected in dialog"};
    case Say::EndInDialog: return {2002, "END expected in Dialog", 2113, "END expected in dialog"};
    case Say::ControlClass: return {2002, "Expected control class name", 2114, "expected control class name"};
    case Say::ControlText: return {2002, "Text string or ordinal expected in Control", 2115, "text string or ordinal expected in control"};
    case Say::ControlId: return {2002, "Expecting number for ID", 2116, "expecting number for ID"};
    case Say::PointSize: return {2002, "Expected numeric point size", 2117, "expected numeric point size"};
    case Say::FaceName: return {2002, "Expected font face name", 2118, "expected font face name"};
    case Say::DialogTitle: return {2002, "Expecting quoted string in dialog title", 2119, "expecting quoted string in dialog title"};
    case Say::DialogClass: return {2002, "Expecting quoted string in dialog class", 2120, "expecting quoted string in dialog class"};
    case Say::BeginInMenu: return {2002, "BEGIN expected in menu", 2121, "BEGIN expected in menu"};
    case Say::MenuKind: return {2002, "Unknown Menu SubType", 2122, "unknown menu subtype"};
    case Say::EndInMenu: return {2002, "END expected in menu", 2123, "END expected in menu"};
    case Say::EmptyMenu: return {2002, "Empty menus not allowed", 2124, "empty menus not allowed"};
    case Say::MenuId: return {2002, "Expected ID value for Menuitem", 2125, "expected ID value for menu item"};
    case Say::MenuText: return {2002, "Expected Menu String", 2126, "expected menu string"};
    case Say::VersionWords: return {2002, "Version WORDs separated by commas expected", 2127, "version WORDs separated by commas expected"};
    case Say::VersionNumber: return {2002, "DWORD expected", 2128, "DWORD expected"};
    case Say::BeginInVersion: return {2002, "BEGIN expected in VERSIONINFO resource", 2129, "BEGIN expected in VERSIONINFO resource"};
    case Say::VersionKey: return {2002, "Expecting quoted string for key", 2131, "expecting quoted string for key"};
    case Say::VersionStatement: return {2002, "Expected VALUE, BLOCK, or, END keyword.", 2132, "expected VALUE, BLOCK, or END keyword"};
    case Say::VersionValue: return {2002, "Unexpected value in value data", 2133, "unexpected value in value data"};
    case Say::BeginInData: return {2002, "BEGIN expected in RCData", 2134, "BEGIN expected in RCDATA"};
    case Say::FileNotFound: return {2002, "File not found: {}", 2135, "file not found: {}"};
    case Say::FontName: return {2002, "Font names must be ordinals", 2143, "font names must be ordinals"};
    case Say::LanguageNumber: return {2002, "Expected Numerical Dialog constant", 2144, "PRIMARY LANGUAGE ID not a number"};
    case Say::StringNumber: return {2002, "Expected numeric constant in string table", 2148, "expected numeric constant in string table"};
    case Say::StringText: return {2002, "Expected String in STRINGTABLE", 2150, "expected string in STRINGTABLE"};
    case Say::StringTwice: return {2002, "Cannot Re-use String Constants", 2151, "cannot reuse string constants"};
    case Say::ControlCharacter: return {2002, "Invalid control character", 2152, "invalid control character"};
    case Say::ControlCharacterRange: return {2002, "Control Character out of range [^A - ^Z]", 2154, "control character out of range [^A - ^Z]"};
    case Say::InvalidKey: return {2002, "Invalid Accelerator", 2155, "invalid accelerator"};
    case Say::KeyExpected: return {2002, "Expected String or Constant Accelerator command", 2156, "expected string or constant accelerator command"};
    case Say::KeyComma: return {2002, "Expected Comma in Accelerator Table", 2157, "expected comma in accelerator table"};
    case Say::KeyKind: return {2002, "Invalid Accelerator Type [ASCII or VIRTKEY]", 2159, "invalid accelerator type [ASCII or VIRTKEY]"};
    case Say::KeyKindMissing: return {2002, "Accelerator Type required [ASCII or VIRTKEY]", 2163, "accelerator type required [ASCII or VIRTKEY]"};
    case Say::DataValue: return {2002, "Unexpected value in RCData", 2164, "unexpected value in RCDATA"};
    case Say::VersionField: return {2002, "Unrecognized VERSIONINFO field;  BEGIN or comma expected", 2167, "unrecognized VERSIONINFO field;  BEGIN or comma expected"};
    case Say::TooLarge: return {2003, "Resource too large", 2168, "resource too large"};
    case Say::ImageFormat: return {2003, "Resource file {} is not in 3.00 format.", 2175, "resource file {} is not in 3.00 format"};
    case Say::ReadError: return {1021, "I/O error reading file.", 1121, "I/O error reading file"};
    case Say::BitmapFormat: return {2003, "Bitmap file {} is not in 3.00 format.", 2170, "bitmap file {} is not in 3.00 format"};
    case Say::BitmapHeader: return {2003, "Unknown DIB header format", 2171, "unknown DIB header format"};
    case Say::NumberExpected: return {2002, "Expected Numerical Dialog constant", 2237, "numeric value expected at {}"};
    case Say::MenuParameter: return {2002, "Unknown Menu SubType", 2236, "required parameter missing"};
    case Say::MenuString: return {2002, "Expected Menu String", 2243, "invalid string expression at {}"};
    case Say::MenuBegin: return {2002, "BEGIN expected in menu", 2239, "BEGIN expected at {}"};
    case Say::KeyWithoutVirtual: return {4003, "SHIFT or CONTROL used without VIRTKEY", 4203, "SHIFT or CONTROL used without VIRTKEY"};
    case Say::KeyNotVirtual: return {4004, "ASCII character not equivalent to virtual key code", 4204, "ASCII character not equivalent to virtual key code"};
    case Say::ControlTwice: return {4000, "duplicate dialog control ID {}", 2182, "duplicate dialog control ID {}"};
    case Say::FontTwice: return {4000, "duplicate font ID {}", 2181, "duplicate font ID {}"};
    case Say::Preprocessor: return {0, "{}", 0, "{}"};
    }
    return {};
}

// `{}` of the text replaced.
std::string filled(std::string_view text, const std::string& argument) {
    const std::size_t at = text.find("{}");
    if (at == std::string_view::npos) return std::string(text);
    return std::string(text.substr(0, at)) + argument + std::string(text.substr(at + 2));
}

}  // namespace

std::string text_of(const Fault& fault, bool is_32) {
    const Message m = message(fault.what);
    if (fault.what == Say::Preprocessor) return fault.argument;
    if (fault.what == Say::ReadError) return is_32 ? std::format("RC : fatal error RC{}: {}", m.number_32, m.text_32) : std::format("RC : fatal error RW{}: {}", m.number_16, m.text_16);
    const bool is_warning = fault.what == Say::KeyWithoutVirtual || fault.what == Say::KeyNotVirtual || fault.what == Say::ControlTwice;
    const std::string_view kind = is_warning ? "warning" : "error";
    if (is_32) {
        // (some have a blank before the colon there, some have not)
        const std::string_view colon = is_warning || fault.what == Say::FontTwice ? ": " : " : ";
        return std::format("{} ({}) : {} RC{}{}{}", fault.at.file, fault.at.line, kind, m.number_32, colon, filled(m.text_32, fault.argument));
    }
    const std::string_view colon = m.number_16 == 2001 ? " : " : ": ";
    return std::format("{}({}) : {} RW{}{}{}", fault.at.file, fault.at.line, kind, m.number_16, colon, filled(m.text_16, fault.argument));
}

}  // namespace cb::build::rc
