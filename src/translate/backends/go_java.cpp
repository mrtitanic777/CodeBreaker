// translate/backends/go_java.cpp -- the entry points of the Go back end for Java: the program's Go text, and building it (see go_java.hpp).

#include "translate/backends/go_java.hpp"

#include "core/fs.hpp"
#include "java/paths.hpp"
#include "translate/backends/go_java_internal.hpp"

namespace cb::translate::backends::go_java {

namespace stdfs = std::filesystem;

stdfs::path default_runtime_dir() { return java::JavaData::locate().root().parent_path() / "translate" / "runtime" / "go"; }

std::optional<stdfs::path> find_go() { return go_emit::find_go(); }

std::string program(Arena& arena, std::span<ir::Node* const> units, const std::string& main) {
    detail::Program prog(arena, units, main);
    return prog.write();
}

go_emit::Package package(Arena& arena, std::span<ir::Node* const> units, const std::string& main, const stdfs::path& runtime_dir) {
    return {"javaprog", program(arena, units, main), "jrt", runtime_dir.empty() ? default_runtime_dir() : runtime_dir};
}

Built build(Arena& arena, std::span<ir::Node* const> units, const stdfs::path& out, const BuildOptions& options) {
    go_emit::Package pkg;
    try {
        pkg = package(arena, units, options.main, options.runtime_dir);
    } catch (const Decline& declined) {   // a program the back end does not write is an answer, not a failure
        return {std::nullopt, std::string("Decline: ") + declined.what()};
    }
    return go_emit::build(pkg, out, {options.compiler, options.timeout});
}

}  // namespace cb::translate::backends::go_java
