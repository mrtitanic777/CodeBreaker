// conform/pairs.hpp -- the C# kit's language pairs, each judged: the source run in its own runtime beside the
// translation in the target's (translate/program_judge.hpp).
//
//     Pairs pairs{.sdk = *sdk, .csharp = frontend, .arena = arena};
//     pairs.csharp_to_csharp(files, work);        // Roslyn front end -> L2 -> the C# back end
//     pairs.java_to_csharp(src_dir, "pkg.Main", work, java_side);
//     pairs.jvm_to_csharp(src_dir, "pkg.Main", work, java_side);   // the same, through the bytecode and the decompiler
//
// Each gives a Verdict: the judge's verdict and detail, what a front or back end declined (where, kind, why), the translation
// written, and the two runs. The Java side and the C++ side belong to the Java lane (a JDK, its front end and the API maps; the
// converter and the host compiler): the caller hands them in, so a host without them still judges C# to C#.
#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/arena.hpp"
#include "translate/java/apimap.hpp"
#include "translate/frontends/java/frontend.hpp"
#include "translate/java_judge.hpp"
#include "translate/program_judge.hpp"
#include "translate/dotnet/package.hpp"
#include "translate/frontends/csharp/frontend.hpp"

namespace cb::translate::pairs {

// What a front or back end declined: where, which kind of construct, why. Written "<where> <kind>: <why>" in the judge's detail.
struct Refusal {
    std::string where, kind, why;
    std::string text() const { return where + " " + kind + ": " + why; }
};

struct Verdict {
    program_judge::Verdict verdict = program_judge::Verdict::NoOriginal;
    std::string detail;
    std::vector<Refusal> refused;
    std::vector<std::filesystem::path> files;   // the translation written (a folder, for C++)
    std::optional<program_judge::Run> original, translation;
};

// A Java program's side of a pair: javac's front end, the API maps and runtime of the C# back end's Java library, a JDK to run it.
struct JavaSide {
    cb::java::frontend::DumpTools tools;
    const cb::java::apimap::Registry* registry = nullptr;
    std::filesystem::path runtime_dir;          // JavaRt.cs and the other runtime files
    std::optional<java_judge::Jdk> jdk;
};

struct Pairs {
    const dotnet::Sdk& sdk;
    const frontends::csharp::Frontend& csharp;
    Arena& arena;       // the units are made in it

    // C# files -> units and what the front end refused.
    frontends::csharp::Program units(const std::vector<std::filesystem::path>& files, const std::filesystem::path& work) const;

    Verdict csharp_to_csharp(const std::vector<std::filesystem::path>& files, const std::filesystem::path& work,
                             const std::optional<std::string>& main = std::nullopt) const;
    Verdict java_to_csharp(const std::filesystem::path& src_dir, const std::string& main, const std::filesystem::path& work,
                           const JavaSide& java) const;
    // The same program from its bytecode: compiled by javac (--release 8, or 17), decompiled by Fernflower into L2 (java/decompiler/lower_l2),
    // written by the C# back end with Java's library, and run beside the Java program.
    Verdict jvm_to_csharp(const std::filesystem::path& src_dir, const std::string& main, const std::filesystem::path& work,
                          const JavaSide& java) const;
};

}  // namespace cb::translate::pairs
