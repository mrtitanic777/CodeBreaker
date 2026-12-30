// app/convert.hpp -- the conversion pipeline behind the CodeBreaker window and `codebreaker convert`: one file in (or a Java game's folder: a
// project workspace, a decompiled game, a Java source tree), a folder of source code out.
//
//     convert::Request request{.input = "game.gb", .converted_root = "Converted"};
//     convert::Outcome done = convert::convert(request, convert::standard_planner(config), report, cancel);
//     done.state     Done | Unsupported | Failed | Cancelled;  done.output the folder;  done.message what to tell the person
//
// The run is a state machine. It always starts Idle -> Identifying; then, depending on what the file is, it passes through some of
//
//     Unpacking      only for containers and compressed images (a disc, a cabinet, an archive): its programs are taken out
//     Opening        the file is read and taken apart
//     Disassembling  its code is turned back into assembly source
//     Decompiling    only for lanes whose source is C (Windows 32-bit and 16-bit, DOS, drivers): the functions are decompiled
//     Translating    only when a language other than Original is asked for: the source goes through the translator's hub into that language
//                    (a source file of C# or Python is opened, then translated; counts are functions)
//     Checking       only after Translating where the translator can prove the result: the translation is built and run beside the original and
//                    what both print is compared; the run is Done only when they agree (translate/translate_file.hpp).
//                    Or, after Decompiling, for a program whose lane has a judge (Windows x64 first): the C is built and each function run
//                    beside the original, as `check` does (source/pipeline.hpp judge); the verdicts reach Outcome::functions and the counts
//                    Outcome::checked, and the run is Done whatever they are (a program no judge can run is Done, "not judged" and why)
//     Writing        the source is written into the output folder
//     Building       only for routes that build what they wrote (a Java game's C++): built in the output folder itself, so the build
//                    folder there stays usable (a build that fails ends Failed; the source stays, and the message says where)
//
// and ends in exactly one of Done, Unsupported (CodeBreaker has no way to convert this file; `Outcome::what` says what it is), Failed
// (something went wrong; `message` says what) or Cancelled. Which stages a file passes through is decided by its Route (planner), not by
// the state machine: the machine only enforces the order, keeps the percentage, and cleans up.
//
// Progress is honest. Every stage has a weight (what share of the run it normally takes); inside a stage a route reports real counts
// (functions decompiled of the total, files written of the total) and the percentage follows them. A stage that has no count to give
// stays where it began until it ends; nothing is animated. A route writes into a staging folder next to the output; the Writing stage
// moves the finished files into the output folder one by one, so a run that fails or is cancelled leaves nothing behind, and a folder
// that already exists is never written into (the output is a numbered sibling: lz32, lz32_2, lz32_3 ...).
//
// This module uses no operating-system API: it runs the same on Linux. The routes themselves (convert_backends.cpp) call the writers and the
// decompiler of the other areas.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "base/convert.hpp"
#include "translate/capability.hpp"
#include "store/verdicts.hpp"

namespace cb::app::convert {

// How a route is written, and what it tells the program: base/convert.hpp, where every part finds it.
using cb::convert::Cancelled;
using cb::convert::Compiled;
using cb::convert::FunctionRecord;
using cb::convert::FunctionVerdict;
using cb::convert::NotConvertible;
using cb::convert::Plan;
using cb::convert::Reporter;
using cb::convert::Route;
using cb::convert::State;

// "identifying", "unpacking" ... "done", "unsupported", "failed", "cancelled": stable names for logs, the command line and tests.
std::string_view state_name(State state);
// What a person is told, in plain words: "Identifying the file", "Unpacking", "Opening", "Disassembling", "Decompiling", "Translating", "Checking",
// "Writing the source", "Building".
std::string_view state_label(State state);
// Identifying .. Writing.
bool is_stage(State state);
// Done, Unsupported, Failed, Cancelled.
bool is_final(State state);

// One report of progress, handed to the listener from the thread that runs the conversion.
struct Progress {
    State state = State::Idle;
    std::string label;         // state_label(state)
    std::string detail;        // "12 of 39 functions", "gb.asm": what is being worked on; may be empty
    std::uint64_t done = 0;    // real counts inside the stage; total is 0 when the stage has none
    std::uint64_t total = 0;
    int percent = 0;           // 0..100 over the whole run; never goes down
    // New lines of what the run is producing, since the last report: the file's first bytes as hex while it is identified, then the text of
    // each source file as it lands in the staging folder, then the names of the files written. The window types them out behind the
    // progress (its character stream); nothing else reads them. Only a few are attached to each report, so the stream trickles.
    std::vector<std::string> lines;
};
using ProgressFn = std::function<void(const Progress&)>;

// The verdict a judge's class amounts to: Verified and Weak are Matches, Unverified is Differs, anything else (not run, does not compile, no source,
// a runtime library's) NotChecked.
FunctionVerdict verdict_of(store::Class cls);

using Planner = std::function<Plan(const std::filesystem::path& input)>;

// The weight a stage has unless the route names one.
double default_weight(State stage);

struct Request {
    std::filesystem::path input;
    std::optional<std::filesystem::path> out_dir;      // where the source goes; default <converted_root>/<file stem>
    std::filesystem::path converted_root;              // the "converted" setting's folder; empty: next to the input, <file stem>-converted
};

struct Outcome {
    State state = State::Idle;                 // the final state
    std::string what;                          // what the file is, as identification said ("a PNG image"); empty when unknown
    std::string message;                       // Unsupported / Failed / Cancelled: the sentence to show
    std::filesystem::path output;              // Done: the folder written
    std::vector<State> stages;                 // every state passed through, in order (Identifying first, the final state last)
    std::uint64_t files = 0;                   // Done: files written
    std::string route;                         // the route's name; empty when none was chosen
    std::string language;                      // the plan's language sentence (a program's source language and the back end it takes)
    std::string checked;                       // Done after a translation: how it was proved ("... printed the same output and exited with the same code")
    Compiled compiled;                         // Done, or Failed in Building: whether the source was compiled into a program again
    std::vector<FunctionRecord> functions;     // Done: the functions of the result a route could name, with what it knows of each (empty: the route does not say)
    bool can_recheck = false;                  // the route can judge the result again ("Check again" in the window)
};

// What a person is told of it, always: "Compiled: yes, build/lz32.dll. Ready to run: ...", "Compiled: not attempted. ...", "Compiled: attempted, and it
// failed. ...".
std::string compiled_words(const Compiled& compiled);

// Run the conversion. `cancel` is read between steps; set it from another thread to stop. Never throws: every failure is an Outcome.
Outcome convert(const Request& request, const Planner& planner, const ProgressFn& progress, const std::atomic<bool>& cancel);

// <root>/<stem>, or <stem>_2, <stem>_3 ... when that exists. The folder is not made.
std::filesystem::path unique_output_folder(const std::filesystem::path& root, std::string_view stem);

// "a PNG image" from "PNG image": the right article before a format's name.
std::string with_article(std::string_view what);

// The folder setting "converted" names; empty when it is not set (convert then writes next to the input file).
std::filesystem::path converted_root();

// `codebreaker convert FILE [--to LANG] [--out DIR]`: the words after `convert`; the exit code (0 done, 1 failed, 2 usage, 3 unsupported, 130 cancelled).
int run_command(std::span<const std::string> args);

// The file extensions the window's file picker lists first (".exe", ".gba" ...): the Windows and DOS ones and every registered lane's. The source
// languages' (".cs", ".py" ...) are listed with them.
std::vector<std::string> program_extensions();

// The planner of the program: every route CodeBreaker has (convert_backends.cpp). Needs the settings (cb::config::current()).
// `target` is the language asked for: "original" (or empty) is today's behaviour exactly; any other id of translate/capability.hpp ("cpp17", "csharp")
// plans a translation of a source file, and a target the translator does not support for the file is refused (Plan::refusal) before any work.
Planner standard_planner(const std::string& target = "original");

// The targets for a file, asked of the translator (translate::capability): a source file by its language, a program by the language of its decompiled
// output, anything else the plain list. Not-supported ones carry their reason.
std::vector<translate::capability::Target> targets_for(const std::filesystem::path& file);

// The language last chosen in the window ("original" when none), kept per user (a small JSON file, config/app.json; the
// environment variable CB_APP_SETTINGS names another file). remember_target writes it; failures to write are ignored.
std::string remembered_target();
void remember_target(const std::string& id);
// The per-user file above (config/app.json). The recent-conversions list is kept beside it.
std::filesystem::path settings_file();

// The hint under "Drag a file here": what the window takes, from what the translator reads (".exe, .dll, ROMs, disc images, source code (.cs .py ...)").
std::string drop_hint();

// The routes' platform list as the window's status bar shows it ("Windows · DOS · Xbox · 45 consoles · Java · .NET"); the count of consoles is
// the lane registry's.
std::string platform_summary();

}  // namespace cb::app::convert
