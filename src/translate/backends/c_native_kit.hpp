// translate/backends/c_native_kit.hpp -- what the tests of the Go and Rust back ends' C rule sets share: a C program of translate/testdata/c_native read by
// clang (its JSON AST, lowered by the clang front end into L2), built and run as C for the reference, and the comparison of a translation's run with it.
#pragma once

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "core/arena.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/testing.hpp"
#include "translate/frontends/clang/lower.hpp"
#include "translate/ir.hpp"

namespace cb::translate::backends::c_native_kit {

namespace stdfs = std::filesystem;

// clang: CB_CLANG, Visual Studio's LLVM, else the PATH's.
inline std::optional<stdfs::path> clang() {
    if (const auto env = fs::get_env("CB_CLANG"); env && stdfs::is_regular_file(fs::from_text(*env))) return fs::from_text(*env);
    const stdfs::path vs = R"(C:\Program Files\Microsoft Visual Studio\18\Community\VC\Tools\Llvm\x64\bin\clang.exe)";
    std::error_code ec;
    if (stdfs::is_regular_file(vs, ec)) return vs;
    return stdfs::path("clang");
}

inline stdfs::path program_path(const std::string& name) { return testing::data_path("translate/testdata/c_native/" + name + ".c"); }

inline stdfs::path work_dir(const std::string& tag) {
    const stdfs::path p = testing::data_path("../work/translate-file-tests") / tag;
    std::error_code ec;
    stdfs::remove_all(p, ec);
    fs::make_dirs(p);
    return p;
}

struct Run {
    std::uint32_t code = 0;
    std::string out;
    bool ok = false;
    std::string why;
};

inline Run run_exe(const stdfs::path& exe) {
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(exe)};
    spec.timeout = std::chrono::seconds(60);
    try {
        const process::ProcessResult r = process::run(spec);
        std::string text(r.out.begin(), r.out.end());
        for (std::size_t at; (at = text.find("\r\n")) != std::string::npos;) text.erase(at, 1);   // (a C program's text mode)
        return {r.exit_code, std::move(text), !r.timed_out, r.timed_out ? "timed out" : ""};
    } catch (const std::exception& e) {
        return {0, "", false, e.what()};
    }
}

// The program built by clang as C, and run.
inline Run reference(const std::string& name, const stdfs::path& work) {
    const stdfs::path exe = work / "reference.exe";
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(*clang()), "-std=c11", "-fwrapv", "-O1", "-w", fs::to_text(program_path(name)), "-o", fs::to_text(exe)};
    spec.err = process::Capture::Merge;
    spec.timeout = std::chrono::seconds(120);
    const process::ProcessResult r = process::run(spec);
    if (r.exit_code != 0) return {0, "", false, "clang: " + std::string(r.out.begin(), r.out.end()).substr(0, 300)};
    return run_exe(exe);
}

// The L2 unit of a program: clang's JSON AST lowered by the clang front end.
inline ir::Node* lower(Arena& arena, const std::string& name) {
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(*clang()), "-std=c11", "-Wno-everything", "-Xclang", "-ast-dump=json", "-fsyntax-only", fs::to_text(program_path(name))};
    spec.timeout = std::chrono::seconds(120);
    const process::ProcessResult r = process::run(spec);
    if (r.exit_code != 0) throw std::runtime_error("clang: " + std::string(r.err.begin(), r.err.end()).substr(0, 300));
    frontends::clang::Options options;
    options.main_path = fs::to_text(program_path(name));
    return frontends::clang::lower_text(arena, std::string(r.out.begin(), r.out.end()), options).unit;
}

}  // namespace cb::translate::backends::c_native_kit
