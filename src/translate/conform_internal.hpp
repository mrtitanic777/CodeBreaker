// translate/conform_internal.hpp -- what the suite's parts share: the job an adapter is given and what a whole run keeps once for all of its jobs.
#pragma once

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

#include "core/arena.hpp"
#include "core/process.hpp"
#include "java/apimap.hpp"
#include "translate/conform.hpp"
#include "translate/decline.hpp"
#include "translate/dotnet/judge.hpp"
#include "translate/ir.hpp"
#include "translate/judge_c_java_command.hpp"

namespace cb::translate::conform {

// Kept once for a run: the things that are costly to make and only read afterwards.
struct Shared {
    explicit Shared(Environment e) : environment(std::move(e)) {}
    Environment environment;

    // Java's library mapping, loaded on first use.
    const java::apimap::Registry& java_registry();
    // The C-to-Java judge's host (the library mapping the Java back end writes C's library calls with), made on first use.
    const judge_c_java::ProductionHost& c_java_host();

private:
    std::once_flag registry_once_, host_once_;
    std::unique_ptr<java::apimap::Registry> registry_;
    std::unique_ptr<judge_c_java::ProductionHost> host_;
};

// One program through one back end: what an adapter reads and writes.
struct Job {
    Shared& shared;
    const Case& program;
    std::string expected;              // the reference output
    std::filesystem::path work;        // the job's own folder (made empty; the runner removes it)
    Arena arena;                       // the units are made in it
    std::vector<ir::Node*> units;      // the program's L2 (Unit nodes, `lang` set)

    Job(Shared& s, const Case& c, std::string reference, std::filesystem::path folder)
        : shared(s), program(c), expected(std::move(reference)), work(std::move(folder)) {}

    // The checkout's config folder and what is in it that the back ends use.
    std::filesystem::path config_root() const;

    // The verdict of a translation that ran: `run` against the reference. `built` is false when the target's compiler rejected it.
    Outcome compare(const translate::dotnet::judge::Run& run) const;
};

// Runs a built program (the Java-source back ends' runtimes take the main class from JRT_MAIN) and returns what it printed.
translate::dotnet::judge::Run run_executable(const std::filesystem::path& exe, const std::string& main_class, std::chrono::seconds timeout = std::chrono::seconds(60));

// What a finished program printed and how it ended, as the judge compares it (a timeout has no exit code).
translate::dotnet::judge::Run run_of(const process::ProcessResult& ran);

// A build that failed: NoCompile with the first errors of its merged output.
Outcome no_compile(const process::ProcessResult& built);

// A back end's refusal (translate/decline.hpp) as the Refused outcome, its reason kept.
Outcome declined(const Decline& d);

// The units through a rule set first, then `next`; what the rules decline is Refused. via_c: C to C# (rules::c_csharp);
// via_java: C# to Java (rules::csharp_java), for the back ends that write Java-shaped programs.
using UnitsAdapter = Outcome (*)(Job&, std::span<ir::Node* const>);
Outcome via_c(Job& job, const std::function<Outcome(std::span<ir::Node* const>)>& next);
Outcome via_c(Job& job, UnitsAdapter next);
Outcome via_java(Job& job, UnitsAdapter next);

// The zero-argument functions a frozen Python module is judged by: its run_* functions, in the unit's order. Each prints one JSON answer.
std::vector<std::string> python_runs(const ir::Node& unit);

// The C# programs of the suite written by the Java-shaped back ends, after the rule set csharp (conform_adapters_managed.cpp).
Outcome ca_csharp_as_java(Job& job);
Outcome ca_csharp_as_c(Job& job);

// Java, C# and C programs written as Object Pascal and built with Free Pascal (conform_adapters_pascal.cpp).
Outcome ca_java_pascal(Job& job);
Outcome ca_csharp_pascal(Job& job);
Outcome ca_c_pascal(Job& job);

// Java, C# and C programs written as VB.NET and built with the SDK's vbc (conform_adapters_vbnet.cpp).
Outcome ca_java_vbnet(Job& job);
Outcome ca_csharp_vbnet(Job& job);
Outcome ca_c_vbnet(Job& job);

// C# and C programs written as Visual Basic 6 and built with VB6.EXE (conform_adapters_vb6.cpp).
Outcome ca_csharp_vb6(Job& job);
Outcome ca_c_vb6(Job& job);

// Java, C# and C programs written as Objective-C (type-checked with clang) and as Swift (built with swiftc): conform_adapters_objc.cpp, conform_adapters_swift.cpp.
Outcome ca_java_objc(Job& job);
Outcome ca_csharp_objc(Job& job);
Outcome ca_c_objc(Job& job);
Outcome ca_java_swift(Job& job);
Outcome ca_csharp_swift(Job& job);
Outcome ca_c_swift(Job& job);

// Java and C# programs written as Scala 3 and built with scalac (conform_adapters_scala.cpp).
Outcome ca_java_scala(Job& job);
Outcome ca_csharp_scala(Job& job);

// Java and C# programs written as Kotlin and built with kotlinc (conform_adapters_kotlin.cpp).
Outcome ca_java_kotlin(Job& job);
Outcome ca_csharp_kotlin(Job& job);

// C# and C programs written as F# and built with the SDK's fsc (conform_adapters_fsharp.cpp).
Outcome ca_csharp_fsharp(Job& job);
Outcome ca_c_fsharp(Job& job);

// Java, C# and C programs written as D, Fortran, Ada and Zig (conform_adapters_proc.cpp).
Outcome ca_java_d(Job& job);
Outcome ca_csharp_d(Job& job);
Outcome ca_c_d(Job& job);
Outcome ca_java_fortran(Job& job);
Outcome ca_csharp_fortran(Job& job);
Outcome ca_c_fortran(Job& job);
Outcome ca_java_ada(Job& job);
Outcome ca_csharp_ada(Job& job);
Outcome ca_c_ada(Job& job);
Outcome ca_java_zig(Job& job);
Outcome ca_csharp_zig(Job& job);
Outcome ca_c_zig(Job& job);

// A Refused outcome for a back end's `why` of the form "Decline: ...", a NoCompile outcome for any other.
Outcome built_or_declined(const std::string& why);

}  // namespace cb::translate::conform
