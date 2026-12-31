// symbols/windows_headers.hpp -- the headers of Windows for C and C++ programs, made from CodeBreaker's lists when a program asks for one.
//
//     const WindowsHeaders headers = WindowsHeaders::read(folder);      config/knowledge/windows/declarations
//     headers.text("windows.h")                                         what `#include <windows.h>` reads; nothing for a header that is not known
//     WindowsHeaders::read16(folder)                                    the same for 16-bit programs, from windows16.txt and declared16.txt
//
// The functions, plain numbers and DLLs come from windows32.txt. declared32.txt has what else a program needs: types, structures with the
// types of their fields, constants with a type, strings, and macros. An entry a line, its cells apart by tabs:
//
//     I  header  other header  when            the first includes the second: before its own text; "after" it; "full": after it, not with
//                                              WIN32_LEAN_AND_MEAN; "if ...": after it, under this #if; "part": what the first declares stands in the second
//     T  name  header  type  before  after  "strict"   typedef type before-name-after ("strict": FARPROC without STRICT)
//     U  name  header  type  before  after     the same name where UNICODE is defined
//     H  name  header  "far"                   a handle: a type of its own with STRICT, else HANDLE (in 16 bits UINT, a far one DWORD)
//     R  tag  header  struct|union  packing  then for each field: type  before  name  after
//     E  tag  header  then for each item: name  value
//     N  name  header  type  value             a number of this type ("=resource": a resource's number as a name); 8L is a long
//     Z  name  header  t|a|w  text             a string: as TEXT has it, of char, of WCHAR
//     A  name  header                          the name means nameA or nameW
//     M  name  header  (parameters)  body      any other macro
//     L  (empty)  header  text                 a line as it stands
//     Y  name  header  base  identifier  then for each method of its own: result  name  parameters' types
//                                              an OLE interface: a class for C++, a table of functions for C; IID_name with it
//     G  name  header  identifier              any other identifier (a class's)
//
// A tag that starts with # stands for none: the record or enum is written where it is used. The order is the one they are declared in.
#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cb::symbols::windows_headers {

class WindowsHeaders {
public:
    WindowsHeaders() = default;
    WindowsHeaders(WindowsHeaders&&) = default;
    WindowsHeaders& operator=(WindowsHeaders&&) = default;
    WindowsHeaders(const WindowsHeaders&) = delete;   // (the headers point at the entries)
    WindowsHeaders& operator=(const WindowsHeaders&) = delete;

    // The lists of a folder; without them there is no header.
    static WindowsHeaders read(const std::filesystem::path& folder);
    static WindowsHeaders read16(const std::filesystem::path& folder);
    // The same from the lists' texts. Throws FormatError for a line that is no entry.
    static WindowsHeaders parse(std::string_view functions_and_numbers, std::string_view declared, bool is_16 = false);

    // A header's text by its file name, in any case.
    std::optional<std::string> text(std::string_view name) const;
    std::vector<std::string> names() const;

private:
    struct Entry {
        char kind = 0;
        std::vector<std::string> cells;   // after the first
        std::string cell(std::size_t k) const { return k < cells.size() ? cells[k] : std::string(); }
    };
    struct Needed {
        std::string header;
        std::string when;
    };
    struct Header {
        std::vector<Needed> needs;
        std::vector<const Entry*> entries;                              // of declared32.txt
        std::vector<std::vector<std::string>> functions, numbers;       // the cells of windows32.txt
    };

    std::string body_of(const Entry& record, int depth) const;
    const Entry* nameless_in(std::string_view type) const;
    std::string written_out(const std::string& type, int depth) const;
    std::vector<const Entry*> bases_and(const Entry& interface_entry) const;
    std::string interface_of(const Entry& entry) const;
    std::string packed(const std::string& packing, const std::string& record) const;
    void write(std::string& out, const Entry& entry) const;

    bool is_16_ = false;
    std::vector<Entry> entries_;
    std::map<std::string, Header> headers_;
    std::map<std::string, std::string, std::less<>> part_of_;
    std::map<std::string, const Entry*, std::less<>> nameless_;   // the records and enums without a tag
    std::map<std::string, const Entry*, std::less<>> interfaces_;
};

}  // namespace cb::symbols::windows_headers
