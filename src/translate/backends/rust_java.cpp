// translate/backends/rust_java.cpp -- the entry points of the Rust back end for Java: the program's Rust text, and building it (see rust_java.hpp).

#include "translate/backends/rust_java.hpp"

#include "core/fs.hpp"
#include "java/paths.hpp"
#include "translate/backends/rust_java_internal.hpp"

namespace cb::translate::backends::rust_java {

namespace stdfs = std::filesystem;

stdfs::path default_runtime_dir() {
    // the Java lane's folder is codebreaker/java; the Rust runtime is beside it, under translate
    return java::JavaData::locate().root().parent_path() / "translate" / "runtime" / "rust";
}

std::optional<stdfs::path> find_rustc() { return rust_emit::find_rustc(); }

std::string program(Arena& arena, std::span<ir::Node* const> units, const std::string& main) {
    detail::Program prog(arena, units, main);
    return prog.write();
}

rust_emit::Package package(Arena& arena, std::span<ir::Node* const> units, const std::string& main, const stdfs::path& runtime_dir) {
    return {program(arena, units, main), runtime_dir.empty() ? default_runtime_dir() : runtime_dir, "jrt.rs"};
}

Built build(Arena& arena, std::span<ir::Node* const> units, const stdfs::path& out, const BuildOptions& options) {
    rust_emit::Package pkg;
    try {
        pkg = package(arena, units, options.main, options.runtime_dir);
    } catch (const Decline& declined) {   // a program the back end does not write is an answer, not a failure
        return {std::nullopt, std::string("Decline: ") + declined.what()};
    }
    return rust_emit::build(pkg, out, {options.compiler, false, true, options.timeout});
}

}  // namespace cb::translate::backends::rust_java
