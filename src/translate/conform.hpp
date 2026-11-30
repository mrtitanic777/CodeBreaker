// translate/conform.hpp -- the conformance suite: every back end measured by the same programs (docs/EMIT_ALL_LANGUAGES.md, part 2).
//
// The corpus (translate/testdata/conform) is small programs, one per language construct, each frozen as L2 (the typed tree every front end
// produces) together with the output the original program printed. The suite takes each program through each back end:
//
//     emit (the back end writes the L2 as its language)  ->  compile (the target's own toolchain)  ->  run  ->  compare with the reference
//
// and says what happened with one verdict:
//
//     agrees     it printed what the reference printed and exited 0
//     refused    the back end (or the front end, when the frozen L2 holds a node it does not read) declined, and said why: an honest gap
//     wrong      it built and ran and did not print the reference: a miscompile
//     no-compile it wrote the program and the target's compiler rejected it
//     not-wired  this back end has no way to take L2 of that source language yet (not a failure of the program)
//     skipped    the toolchain the case needs is not on this computer
//
// The back ends come from the registry (registry.hpp): a row for each language a back end writes, whatever the source. What a back end does
// with L2 of a source language is an Adapter below: a back end with a rule set for a source language and an adapter for it is run; one with
// a rule set and no adapter is "not-wired" with that said; one with neither is "not-wired" too. A new back end that registers itself shows in
// the matrix at once and gets its column of results when its adapter is added to `adapters()` (conform_adapters.cpp).
//
// Results are cached on what they depend on (the L2, the reference, the program's own build, the runtime folders, the toolchains), so a rerun
// of an unchanged back end costs nothing.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/config.hpp"
#include "core/arena.hpp"
#include "core/cli.hpp"
#include "translate/ir.hpp"
#include "translate/registry.hpp"

namespace cb::translate::conform {

enum class Verdict { Agrees, Refused, Wrong, NoCompile, NotWired, Skipped };
std::string_view word(Verdict verdict);                      // "agrees", "refused", "wrong", "no-compile", "not-wired", "skipped"
std::optional<Verdict> verdict_of(std::string_view text);   // the inverse of word()

// One program of the corpus.
struct Case {
    std::string id;            // "inheritance.java": the construct and the source language
    std::string construct;     // "inheritance"
    std::string title;         // what the program checks, in a sentence
    std::string lang;          // the source language of the program, which is the L2's `lang`: "java", "csharp", "c"
    std::string name;          // the file stem: "Inheritance"
    std::string main;          // the class whose main runs (empty for C)
    std::filesystem::path source, l2, expected;
};

struct Corpus {
    std::filesystem::path root;
    std::vector<Case> cases;
    // Reads root/index.json. Throws Error when it is missing or malformed.
    static Corpus load(const std::filesystem::path& root);
    // The checked-in corpus of this checkout (src/translate/testdata/conform).
    static std::filesystem::path default_root(const config::Config& config);
};

// What the suite needs from the machine and the checkout.
struct Environment {
    config::Config config;
};

struct Result {
    std::string case_id, construct, lang, target;   // target: a language id of the registry ("cpp17")
    Verdict verdict = Verdict::NotWired;
    std::string detail;                              // why, or the first difference
    bool cached = false;
    double seconds = 0;
};

struct Options {
    std::vector<std::string> backends;     // language ids to run (empty: every back end of the registry)
    std::vector<std::string> constructs;   // construct names (empty: all)
    std::vector<std::string> langs;        // source languages (empty: all)
    unsigned jobs = 8;                     // programs in flight at once
    bool keep = false;                     // leave the work folders
    bool refresh = false;                  // ignore the cache
    std::filesystem::path work;            // empty: <checkout>/work/conform-run
    std::function<void(const Result&)> progress;   // called as each result is in (any thread; serialised)
};

// What a back end does with the L2 of one source language: written, built and run; the verdict and why.
struct Outcome {
    Verdict verdict = Verdict::NotWired;
    std::string detail;
};

struct Job;                                  // (what an adapter is given: conform_adapters.cpp)
struct Adapter {
    std::string target;                      // the back end's language id
    std::string from;                        // the source language of the L2 it takes
    std::vector<std::string> needs;          // tools: "jdk", "dotnet", "cxx", "cc", "go", "rustc"
    std::function<Outcome(Job&)> run;
};
// Every adapter; a new back end's is added here.
const std::vector<Adapter>& adapters();

// The back ends the suite measures: each language the registry has a back end for, in the registry's order.
struct Target {
    std::string id, name;
};
std::vector<Target> targets(const registry::Registry& registry);

// The tool phrase when the tool is missing from this computer ("a JDK (java and javac)"), empty when it is there.
std::string missing_tool(const std::string& tool);

// Runs the suite. The results come in the order cases (corpus order) x targets (registry order).
std::vector<Result> run(const Environment& environment, const Corpus& corpus, const registry::Registry& registry, const Options& options);

// Regenerates a case's frozen L2 and reference from its source: the source's own front end, and the original program run. Returns what it did
// ("12 units, 41 lines") and throws Error when the original does not run.
std::string freeze(const Environment& environment, const Corpus& corpus, const Case& program);

// ---- the report -------------------------------------------------------------------------------------------------------------------------

// The matrix: a row for each program, a column for each target, a cell with the verdict.
std::string matrix(const std::vector<Result>& results, const std::vector<Target>& targets);
// One row for each target: how many agree, refused, wrong, did not compile, are not wired, skipped.
std::string summary(const std::vector<Result>& results, const std::vector<Target>& targets);
// Every result that is not an agreement or a missing wire, with its reason.
std::string details(const std::vector<Result>& results);

cli::Command command(const Environment& environment);

}  // namespace cb::translate::conform
