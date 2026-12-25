// translate/program_judge.hpp -- the judge for whole programs: a program run in its own runtime, its translation in the target's, and what they do
// compared (docs/design/translator.md, "The judge for every pair"). Every language uses it; what runs a program of one language is with that
// language (translate/dotnet/judge.hpp, translate/java_judge.hpp).
//
// What is compared is what a program says to the outside: its standard output, byte for byte after line endings are
// made the same, and its exit code. A verdict is one of
//
//     Equivalent   both ran; the same output and exit code
//     Divergent    both ran; the output or the exit code differs (the first differing line is kept)
//     Refused      the translator declined something in the program (its ledger says what and why), so the translation
//                  is not complete and is not run
//     NoCompile    the translation did not compile (the compiler's first errors are kept)
//     NoOriginal   the original did not build or run (nothing to judge against)
//
//     Judgement j = program_judge::compare(original_run, translated_run);
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace cb::translate::program_judge {

inline constexpr std::chrono::seconds kTimeout{120};   // how long a program may run

// One program run: built (ok), its exit code (nullopt: it did not finish), standard output and error; `log` is the
// build's output.
struct Run {
    bool ok = false;
    std::optional<std::uint32_t> exit;
    std::string out, err, log;
};

enum class Verdict { Equivalent, Divergent, Refused, NoCompile, NoOriginal };

// "equivalent", "divergent", "refused", "no-compile", "no-original": the words the ledgers and reports use.
std::string_view word(Verdict v);

struct Judgement {
    Verdict verdict = Verdict::Equivalent;
    std::string detail;   // what to look at: the first differing line, the compiler's errors, the refusals
};

// Judge a translation against its original. `refused`: what the translator declined, if it did.
Judgement compare(const Run& original, const Run& translation, std::span<const std::string> refused = {});

// Output as compared: line endings made \n, trailing line ends dropped.
std::string normalise(std::string_view output);

// The first compile errors of a compiler's log (twelve lines containing ": error "), else its last 800 bytes.
std::string first_errors(std::string_view log);

// The last `n` bytes, shortened to begin between characters.
std::string_view tail(std::string_view s, std::size_t n);

// A folder made new: removed with what it holds, made again.
void fresh_folder(const std::filesystem::path& work);

}  // namespace cb::translate::program_judge
