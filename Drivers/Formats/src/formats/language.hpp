// formats/language.hpp -- what language was a native program written in, and what built it.
//
//     const language::Verdict v = language::detect(path);          // or detect(bytes) / detect(bytes, table)
//     v.container                     "pe", "pe-dotnet", "elf", "macho", "class", "xex", ...
//     v.candidates                    ranked: {language "cpp", toolchain "msvc", confidence 92, evidence {...}}
//     v.primary()->language           the first of them, nullptr when the file says nothing
//     v.parts                         where the file names its functions: {"cpp", "msvc", 311, "?name@@YAXXZ"}, {"c", "-", 40, "memcpy"}
//     v.summary()                     "C++ (MSVC), 92%: RTTI type descriptors (.?AV); the C++ runtime DLL (msvcp140.dll)"
//     language::of_symbol("_ZN4core3fmt5write17h0123456789abcdefE")        {"rust", "rustc"}
//     language::back_end(v)           which of the translator's target languages the program comes back as
//
// A compiler and its runtime leave marks in what they make: the C++ runtime a program imports, the exception-handling tables, run-time type
// information, mangled names, the sections a toolchain adds, the build-info a Go or Rust binary carries, the metadata of a .NET assembly or a
// class file. A rule of the table says one such mark and how much it is worth; the marks a file has add up, per language, to a confidence.
// The rules are TEXT, config/knowledge/language/signatures.txt (see its head for the format): a language or compiler is added by adding
// lines, not code. The code reads the container (PE, ELF, Mach-O, class file ...) for what a rule names -- the DLLs a program imports, its
// section names, the names it exports -- and runs one multi-pattern scan over the bytes for the rest; a file is read once, in time that
// is a small part of mapping it (a file beyond 48 MB is scanned at its head and its tail).
//
// Per function: a symbol table says what each function is called, and a name says the language that mangled it (`of_symbol`); a program
// that is C++ with a few C files and some assembly shows as several `parts`. A stripped program has no such names, and says so (no parts).
//
// The verdict is a judgement from marks, not a proof: a C++ program written in C's style, with none of C++'s marks, reads as C, and
// every verdict carries the marks it rests on.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "core/bytes.hpp"

namespace cb::formats::language {

// One language of a file, with what it rests on.
struct Candidate {
    std::string language;                // "c", "cpp", "pascal", "go", "rust", "csharp" ... (the ids of the table)
    std::string toolchain;               // "msvc", "gcc", "clang", "watcom", "borland", "delphi", "rustc" ... ("-" when the marks do not say)
    int confidence = 0;                  // 0..99
    std::vector<std::string> evidence;   // each mark, "<what it is> (<where>)"
};

// Functions of one language among those whose names the file keeps.
struct Part {
    std::string language, toolchain;
    std::size_t functions = 0;
    std::string example;                 // the first such name
};

struct Verdict {
    std::string container;               // what the file is, as far as reading the languages needs it
    std::vector<Candidate> candidates;   // the languages the file is written in, best first (confidence 20 and over)
    std::vector<Part> parts;             // by number of functions, largest first; empty when the file keeps no function names
    std::string note;                    // what the file does not let the detector say ("stripped: no function names")

    const Candidate* primary() const { return candidates.empty() ? nullptr : &candidates.front(); }
    const Candidate* find(std::string_view language) const;
    // "C++ (MSVC), 92%: <the two strongest marks>"; "language not established" when the file says nothing.
    std::string summary() const;
    // The same, every candidate and every mark, one per line.
    std::string report() const;
};

// ---- the rules -------------------------------------------------------------------------------------------------------------------------

class Table {
public:
    // Parses the text of a signatures file; throws cb::Error naming the line of a malformed rule.
    static Table parse(std::string_view text);
    // config/knowledge/language/signatures.txt of the checkout, read once.
    static const Table& standard();
    Table();
    ~Table();
    Table(Table&&) noexcept;
    Table& operator=(Table&&) noexcept;

    std::size_t rules() const;
    std::string display(std::string_view language) const;     // "C++" for "cpp"; the id itself for one the table does not name
    std::string toolchain_name(std::string_view id) const;    // "MSVC" for "msvc"
    // The translator's language id a program in `language` comes back as ("cpp17"), empty when the table names none.
    std::string back_end(std::string_view language, std::string_view toolchain) const;

    struct Impl;   // (opaque: the rules and the scan's automaton)
    const Impl& impl() const { return *impl_; }

private:
    std::unique_ptr<Impl> impl_;
};

// ---- detecting -------------------------------------------------------------------------------------------------------------------------

Verdict detect(ByteView file, const Table& table);
Verdict detect(ByteView file);                                    // the standard table
Verdict detect(const std::filesystem::path& file);                // the file is mapped, not read; unreadable: an empty verdict with a note

// The language and toolchain that mangled (or named) one function; empty language for a plain C-style name or one the table does not know.
struct Named {
    std::string language, toolchain;
};
Named of_symbol(std::string_view name, const Table& table);
Named of_symbol(std::string_view name);

// ---- the back end ----------------------------------------------------------------------------------------------------------------------

// Which of the translator's languages a detected program is written back as.
struct BackEnd {
    std::string language;        // the program's source language, display name ("C++")
    std::string target;          // the translator's language id ("cpp17"); empty when the table names none
    std::string note;            // one sentence for the person: what the program is and what happens (wired or said so plainly)
};
// `available(id)`: whether the translator has a back end that writes a native program as that language today.
template <class Available>
BackEnd back_end(const Verdict& v, const Table& table, Available&& available) {
    BackEnd b;
    const Candidate* c = v.primary();
    if (c == nullptr) {
        b.note = "The language this program was written in is not established.";
        return b;
    }
    b.language = table.display(c->language);
    b.target = table.back_end(c->language, c->toolchain);
    const std::string how = b.language + (c->toolchain.empty() || c->toolchain == "-" ? "" : " (" + table.toolchain_name(c->toolchain) + ")");
    if (b.target.empty()) {
        b.note = "Written in " + how + ": CodeBreaker has no back end for that language yet, so it comes back as C.";
    } else if (!available(b.target)) {
        b.note = "Written in " + how + ": the " + b.target + " back end for native programs is not wired yet, so it comes back as C.";
        b.target.clear();
    } else {
        b.note = "Written in " + how + ": it comes back as " + b.target + ".";
    }
    return b;
}

}  // namespace cb::formats::language
