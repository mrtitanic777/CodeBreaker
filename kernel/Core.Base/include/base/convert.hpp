// base/convert.hpp -- how a kind of file is turned into source code: its plan, its route and the stages of it.
//
// The program takes a file, asks what it is, and runs the route it gets (app/convert.hpp). A part that understands a kind of file gives the plan for
// it (`claim` and `claim_last` of base/part.hpp), so the program does not know which kinds there are.
#pragma once

#include <cstdint>
#include <exception>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cb::store {
enum class Class : std::uint8_t;   // (store/verdicts.hpp)
}

namespace cb::convert {

enum class State {
    Idle,
    Identifying,
    Unpacking,
    Opening,
    Disassembling,
    Decompiling,
    Translating,
    Checking,
    Writing,
    Building,
    Done,
    Unsupported,
    Failed,
    Cancelled,
};

// Thrown by a route's reporter when the person cancelled; routes let it pass.
class Cancelled final : public std::exception {
public:
    const char* what() const noexcept override { return "cancelled"; }
};

// Thrown by a route that finds, after it has begun, that it cannot convert the file (a 64-bit program, an image it does not know): the run ends
// Unsupported with `what` and this message.
class NotConvertible final : public std::exception {
public:
    explicit NotConvertible(std::string message) : message_(std::move(message)) {}
    const char* what() const noexcept override { return message_.c_str(); }

private:
    std::string message_;
};

// Whether a function of the result behaves like the original: Matches only when a judge ran both and they agreed, Differs when they did not, NotChecked
// when nothing ran it (most routes today never judge a function; the window then says "Not checked" rather than guess).
enum class FunctionVerdict { NotChecked, Matches, Differs };

// One function of the result: what the Source card's Functions, Check and Compare views list.
struct FunctionRecord {
    std::string name;                          // "LZRead", "sub_00024"
    std::string address;                       // "0x11F0" as the original's address; empty when unknown
    FunctionVerdict verdict = FunctionVerdict::NotChecked;
    std::string source_file;                   // the file of the output folder that holds its source ("lz32.c"); empty when unknown
    int source_line = 0;                       // 1-based line of its definition there; 0 when unknown
    std::optional<store::Class> judged;       // the judge's class when one ran (verdict is verdict_of it): verified, weak, does not compile ...
    friend bool operator==(const FunctionRecord&, const FunctionRecord&) = default;
};

// Whether the source was compiled into a program again, for the person: every conversion says so (Outcome::compiled). A route that reports nothing did
// not try.
struct Compiled {
    enum class State { NotTried, Built, Failed, Stopped };   // Stopped: the person cancelled while it was compiled
    State state = State::NotTried;
    std::filesystem::path program;   // Built: where it is in the output folder ("build/lz32.dll"); empty when it was not kept
    std::string words;               // whole sentences. Built: whether it is ready to run, and what it needs. Else: why there is none, and what to do for one
};

// What a route tells the machine while it works.
class Reporter {
public:
    virtual ~Reporter() = default;
    // Enter a stage (stages are entered in the order of Route::stages; one not entered is skipped). Throws Cancelled when cancelled.
    virtual void enter(State stage) = 0;
    // Real counts inside the current stage. Throws Cancelled when cancelled.
    virtual void count(std::uint64_t done, std::uint64_t total, std::string_view detail = {}) = 0;
    // A cancelled run stops at the next call of enter() or count(); a route that works a long time between them calls this.
    virtual void check() = 0;
    // A sentence for the person about how the result was proved (it reaches Outcome::checked). Only the last one is kept.
    virtual void note(std::string_view) {}
    // Whether the source was compiled again, and what came of it. Only the last one is kept.
    virtual void compiled(Compiled) {}
    // A line of what is being produced right now, for the window's character stream (Progress::lines). The machine already streams the
    // source files a route writes into its staging folder; a route calls this only for output that never becomes a file.
    virtual void preview(std::string_view) {}
    // The functions of the result and what the route knows of each (it reaches Outcome::functions); `can_recheck`: the route can judge them again.
    virtual void functions(std::vector<FunctionRecord>, bool /*can_recheck*/ = false) {}
};

// How one kind of file is converted: the stages it passes through (between Identifying and Writing) and the work itself. `run` reads `input`
// and writes the source into the folder `work` (never the final folder); it enters its stages through the reporter.
struct Route {
    std::string name;                         // "pe", "machine:gb", "container": for logs and tests
    std::vector<State> stages;                // some of Unpacking, Opening, Disassembling, Decompiling, in order; Writing is always last, added by the machine
    std::map<State, double> weights;          // the share of the run a stage takes; those not named have the default (see default_weight)
    std::function<void(Reporter&, const std::filesystem::path& input, const std::filesystem::path& work)> run;
    // Set: the Building stage after Writing, run on the output folder once every file is in it (throws to fail the run).
    // Cancelled while it runs, the run ends Done with the source: only the compile was stopped (Compiled::State::Stopped).
    std::function<void(Reporter&, const std::filesystem::path& out)> build;
};

// What identification found: a sentence for the person ("a PNG image"), and the route when CodeBreaker can convert it.
struct Plan {
    std::string what;                         // "a Windows program (PE, 32-bit)"; empty when the file is not recognised
    std::optional<Route> route;               // none: Unsupported
    std::string refusal;                      // none: the sentence to show instead of "This looks like ... CodeBreaker cannot convert it." (a target that is not supported)
    std::string folder_suffix;                // added to the output folder's name when it is made from the file's name: "_cpp17" gives Converted/Bank_cpp17
    std::string output_name;                  // the output folder's name instead of the input's stem (a folder dropped deep inside a game: the game's)
    std::string language;                     // a program's source language as detection found it, and what is done about it ("Written in C++ (MSVC): ..."); empty when not established
};

// A file or folder a part is asked about.
struct File {
    std::filesystem::path path;
    std::string target;   // the language asked for ("cpp17"); "original" or empty: the source it was made from
    std::string format;   // what the format readers call it ("PE32 executable"); empty: they do not know it, or it is a folder
};

}  // namespace cb::convert
