// translate/java_judge.hpp -- the Java side of the judge for whole programs (translate/program_judge.hpp): compiled with javac and run on the JVM.
#pragma once

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "translate/program_judge.hpp"

namespace cb::translate::java_judge {

using program_judge::Run;

// The JDK of the Java lane.
struct Jdk {
    std::filesystem::path javac, jvm;
};

struct JavaOptions {
    std::vector<std::string> args;
    std::chrono::seconds timeout = program_judge::kTimeout;
    std::vector<std::filesystem::path> classpath;
};
// Compile a Java source tree with javac and run class `main` (qualified) on the JVM. `jdk` is empty when there is none.
Run java(const std::optional<Jdk>& jdk, const std::filesystem::path& src_dir, std::string_view main,
         const std::filesystem::path& work, const JavaOptions& options = {});

}  // namespace cb::translate::java_judge
