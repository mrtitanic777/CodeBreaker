// build/compare/compiler_compare.hpp -- CodeBreaker's 16-bit C compiler beside Microsoft C/C++ 8.00c (Visual C++ 1.52c): the same
// functions, compiled with the same switches, compared by their code.
//
// A folder holds C files. A file's first line may name the switches it is compiled with, each set apart:
//
//     /* switches: /AM /G2sw /Ox; /AM /G2s /Oxs */
//
// What Microsoft's compiler made of NAME.c is recorded beside it in NAME.expected (record), so comparing needs no Microsoft compiler:
//
//     # /AM /G2sw /Ox
//     add_one 55 8b ec 8b 46 06 40 c9 cb
//     call_none 9a .. .. .. .. cb                 (..: a byte the linker fills in)
//
// The bytes are code generated from CodeBreaker's own C; nothing of Microsoft's is in them.
//
// The 32-bit compiler is compared in the same way with several of Microsoft's (Lane): the record of each has its name, NAME.vc20.expected.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/bytes.hpp"
#include "core/ordered_map.hpp"

namespace cb::build::compare {

// A function's code; `filled` is non-zero for each byte the linker fills in. The padding after its end is left out.
struct FunctionCode {
    Bytes code;
    Bytes filled;
};

// Alike, the bytes the linker fills in (they must be the same ones) aside.
bool same_code(const FunctionCode& a, const FunctionCode& b);

// "55 8b .. cb" and back. FormatError for anything else.
std::string code_text(const FunctionCode& code);
FunctionCode code_from_text(std::string_view text);

// What is compared: 16-bit code with Visual C++ 1.52c's, or 32-bit code with that of one of the later ones.
struct Lane {
    enum class Bits : std::uint8_t { Sixteen, ThirtyTwo };
    Bits bits = Bits::Sixteen;
    std::string record;   // whose code it is, as the records' names have it ("vc20", "vc40"); empty: the only one
    bool own_front = false;   // our compiler reads the C with its own front end (build/front), not Open Watcom's

    bool is_32() const { return bits == Bits::ThirtyTwo; }
    // NAME.expected or NAME.vc20.expected beside NAME.c, and agreed.txt or agreed.vc20.txt.
    std::filesystem::path record_of(const std::filesystem::path& source) const;
    std::string agreed_file() const;
};

// The functions of an OMF object (16-bit) or a COFF one (32-bit), in its order.
using Functions = OrderedMap<std::string, FunctionCode>;
Functions functions_of(ByteView object, Lane::Bits bits = Lane::Bits::Sixteen);

// One set of switches and what a compiler made of a file with them; `refused` says why there is no code.
struct Compiled {
    std::string switches;
    Functions functions;
    std::string refused;
};

std::vector<Compiled> parse_expected(std::string_view text);
std::string expected_text(const std::vector<Compiled>& compiled);

// The sets of switches the C file's first line names, or `fallback` alone.
std::vector<std::string> switches_of(std::string_view source, std::string_view fallback);

// CodeBreaker's compiler and Microsoft's (`microsoft`: the folder that holds its BIN and INCLUDE; its path must be short, 62
// characters work and 90 do not) on one file of `folder`.
Compiled compile_ours(const std::filesystem::path& folder, std::string_view source_name, std::string_view switches, const Lane& lane = {});
Compiled compile_microsoft(const std::filesystem::path& microsoft, const std::filesystem::path& folder, std::string_view source_name,
                           std::string_view switches, Lane::Bits bits = Lane::Bits::Sixteen);

// Microsoft's compiler run in `folder`, where O.OBJ is left. Why there is none, or nothing.
std::string microsoft_object(const std::filesystem::path& microsoft, const std::filesystem::path& folder, std::string_view source_name, std::string_view switches);

// One function of one file under one set of switches. No `ours`: our compiler refused the file (why), or left the function out.
struct Row {
    std::string file, switches, function;
    FunctionCode expected;
    std::optional<FunctionCode> ours;
    std::string refused;
    bool same = false;
};

// Every file of `folder` with a record, compiled by our compiler; `jobs` files at once. The rows are in the files' and functions' order.
std::vector<Row> compare_folder(const std::filesystem::path& folder, std::size_t jobs, const Lane& lane = {});

// Every C file of `folder` compiled by Microsoft's compiler and its record written; the files it refused are recorded so.
struct Recorded {
    std::size_t files = 0, refused = 0, functions = 0;
};
Recorded record_folder(const std::filesystem::path& microsoft, const std::filesystem::path& folder, std::string_view fallback, std::size_t jobs,
                       const Lane& lane = {});

// The row's place in a list of the functions that agree: file, switches and function, tabs between.
std::string agreement_line(const Row& row);

// "arithmetic.c   /AM /G2sw /Ox   12 of 49", a line for each file and set of switches, and the sum.
std::vector<std::string> report_lines(const std::vector<Row>& rows, const Lane& lane = {});

}  // namespace cb::build::compare
