// A program of C++ made with WinCompiler, our linker and our own routines alone, and run by Windows (the tests of library_routines32).
#pragma once

#include <algorithm>
#include <chrono>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "build/library_routines32.hpp"
#include "build/own_compiler.hpp"
#include "build/x86link/x86link.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/sys.hpp"
#include "core/testing.hpp"

namespace cb::library_routines32_test {

// Each program writes what it does: +n and -n an object made and destroyed, cn one copied.
inline constexpr std::string_view kHead = R"(extern "C" {
void __stdcall ExitProcess(unsigned); void* __stdcall GetStdHandle(unsigned long); int __stdcall WriteFile(void*, const void*, unsigned long, unsigned long*, void*);
void __stdcall RaiseException(unsigned long, unsigned long, unsigned long, const unsigned long*);
void* __stdcall CreateThread(void*, unsigned long, unsigned long (__stdcall*)(void*), void*, unsigned long, unsigned long*);
unsigned long __stdcall WaitForSingleObject(void*, unsigned long); int __stdcall GetExitCodeThread(void*, unsigned long*); void __stdcall Sleep(unsigned long);
}
void say(const char* s) { unsigned long n = 0, done; while (s[n]) ++n; WriteFile(GetStdHandle(~0ul - 10), s, n, &done, 0); }
void say(const char* s, int n) { say(s); char t[12]; int i = 11; t[11] = 0; do t[--i] = (char)('0' + n % 10); while (n /= 10); say(t + i); say(" "); }
struct T { int n; T(int i) : n(i) { say("+", n); } T(const T& t) : n(t.n + 100) { say("c", n); } ~T() { say("-", n); } };
struct A { int a; A() : a(1) {} virtual int f() { return 10 + a; } };
struct B { int b; B() : b(2) {} virtual int g() { return 20 + b; } };
struct C : A, B { int c; C() : c(3) {} int g() { return 30 + c; } };
struct V : virtual A { int v; V() : v(4) {} int f() { return 40 + v; } };
typedef void (*F)();
void program();
extern "C" void start() { program(); ExitProcess(0); }
)";

struct Ran {
    std::string out;
    int exit = 0;
};

// `body` has the function `program`.
inline Ran run(std::string_view body, const std::vector<std::string>& switches = {}) {
    const fs::ScopedTempDir dir("cb-exceptions32");
    fs::write_text(dir.path() / "t.cpp", std::string(kHead) + std::string(body));
    std::vector<std::string> arguments = {"/nologo", "/c", "/GX", "/NF"};
    arguments.insert(arguments.end(), switches.begin(), switches.end());
    arguments.push_back("t.cpp");
    const auto compiled = build::tools::compile_c(build::tools::Bits::ThirtyTwo, arguments, dir.path());
    CB_CHECK_EQ(compiled.exit_code, 0);
    if (compiled.exit_code != 0) return {compiled.out, -1};
    const Bytes object = fs::read_file(dir.path() / "t.obj");
    std::set<std::string> wanted = build::library_routines32_missing({&object, 1});
    fs::write_file(dir.path() / "library.obj", build::library_routines32_object(wanted));
    std::vector<std::string> line = {"option", "quiet", "format", "windows", "nt", "runtime", "console", "option", "start='_start'", "option", "nodefaultlibs", "name", "t.exe", "file", "t.obj,library.obj"};
    std::vector<build::SystemRoutine> system = build::library_routines32_imports(wanted);
    for (const auto& [name, symbol] : std::vector<build::SystemRoutine>{{"GetStdHandle", "_GetStdHandle@4"}, {"WriteFile", "_WriteFile@20"}, {"CreateThread", "_CreateThread@24"}, {"WaitForSingleObject", "_WaitForSingleObject@8"},
                                                                    {"GetExitCodeThread", "_GetExitCodeThread@8"}, {"Sleep", "_Sleep@4"}, {"ExitProcess", "_ExitProcess@4"}, {"RaiseException", "_RaiseException@16"}})
        if (std::ranges::find(system, symbol, &build::SystemRoutine::symbol) == system.end()) system.push_back({name, symbol});
    for (const auto& [name, symbol] : system) line.insert(line.end(), {"import", "'" + symbol + "'", "KERNEL32." + name});
    const auto linked = build::x86link::link(line, dir.path());
    CB_CHECK_EQ(linked.out + linked.err, "");
    process::ProcessSpec spec;
    spec.argv = {fs::to_text(dir.path() / "t.exe")};
    spec.timeout = std::chrono::seconds(60);
    const auto done = process::run(spec);
    return {std::string(done.out.begin(), done.out.end()), static_cast<int>(done.exit_code)};
}

}  // namespace cb::library_routines32_test
