// swift_program.cpp -- see swift_program.hpp.
#include "build/swift_program.hpp"

#include <array>
#include <format>
#include <mutex>
#include <optional>
#include <set>
#include <string_view>
#include <system_error>

#include "build/library_routines32.hpp"
#include "build/own_front.hpp"
#include "build/tool_run.hpp"
#include "build/period_link.hpp"
#include "core/bytes.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/sys.hpp"
#include "tool_calls.hpp"

namespace cb::build::swift {

namespace stdfs = std::filesystem;
namespace front = translate::frontends::swift;

namespace {

// The object of `text`, or what the compiler said. `folder` is the build's own; `name` is the C file's there.
std::optional<Bytes> swift_object(std::string_view text, const std::string& name, const stdfs::path& folder, std::string& log) {
    fs::make_dirs(folder / "swift");
    fs::write_text(folder / (name + ".c"), text);
    fs::write_text(folder / "runtime.h", front::runtime_h());
    fs::write_text(folder / "swift" / "runtime.h", front::runtime_h());
    // (an object that the linker takes; optimised; no C library; no stack checks; a char has no sign; no warnings, which are about C nobody wrote)
    const ToolOutcome r = own_front::compile_as_cl(Processor::i386, {"/c", "/NF", "/O2", "/Zl", "/Gs", "/J", "/w", "/vc40", "/Fo" + name + ".obj", name + ".c"}, folder);
    if (r.exit_code == 0) return fs::read_file(folder / (name + ".obj"));
    log = r.out + r.err;
    return std::nullopt;
}

// The runtime is the same for every program: compiled once in a run of CodeBreaker.
const Bytes* swift_runtime(const stdfs::path& folder, std::string& log) {
    static std::mutex mutex;
    static std::optional<Bytes> made;
    const std::lock_guard lock(mutex);
    if (!made) made = swift_object(front::runtime_c(), "runtime", folder, log);
    return made ? &*made : nullptr;
}

// What Windows is told of the program: it runs as whoever starts it. Without this Windows takes a 32-bit program with "setup",
// "update" or "patch" in its name for an installer and wants an administrator.
constexpr std::string_view kManifest =
    "<assembly xmlns=\"urn:schemas-microsoft-com:asm.v1\" manifestVersion=\"1.0\"><trustInfo xmlns=\"urn:schemas-microsoft-com:asm.v3\"><security>"
    "<requestedPrivileges><requestedExecutionLevel level=\"asInvoker\" uiAccess=\"false\"/></requestedPrivileges></security></trustInfo></assembly>";

// A .res file with the one resource: an empty entry first, as the format has it, then type 24 (a manifest), id 1.
std::string manifest_resource() {
    std::string out;
    const auto u16 = [&](unsigned v) { out += {static_cast<char>(v & 0xFF), static_cast<char>(v >> 8 & 0xFF)}; };
    const auto u32 = [&](std::size_t v) { u16(static_cast<unsigned>(v & 0xFFFF)), u16(static_cast<unsigned>(v >> 16)); };
    const auto entry = [&](unsigned type, unsigned id, std::string_view data) {
        u32(data.size());
        u32(32);   // (this header's size)
        u16(0xFFFF), u16(type), u16(0xFFFF), u16(id);
        for (int i = 0; i < 4; ++i) u32(0);
        out += data;
        out.resize((out.size() + 3) / 4 * 4, '\0');
    };
    entry(0, 0, "");
    entry(24, 1, kManifest);
    return out;
}

// The functions of Windows the runtime calls, each with the bytes of its arguments.
constexpr std::array<std::string_view, 13> kImports = {"ExitProcess@4", "GetCommandLineW@0", "GetConsoleMode@8", "GetEnvironmentVariableA@12", "GetProcessHeap@0", "GetStdHandle@4", "GetTickCount@0",
                                                       "HeapAlloc@12",  "HeapFree@12",       "QueryPerformanceCounter@4", "ReadFile@20",     "WriteConsoleW@20", "WriteFile@20"};

// The build's own folder beside the program, gone at its end.
struct SwiftFolder {
    stdfs::path path;
    explicit SwiftFolder(const stdfs::path& exe) : path(stdfs::path(exe).concat(".building")) { fs::make_dirs(path); }
    ~SwiftFolder() {
        std::error_code ec;
        for (const char* name : {"program.c", "program.obj", "runtime.c", "runtime.obj", "swift/runtime.h", "swift", "runtime.h", "program.lnk", "manifest.res", "program.exe"}) stdfs::remove(path / name, ec);
        stdfs::remove(path, ec);
    }
    SwiftFolder(const SwiftFolder&) = delete;
    SwiftFolder& operator=(const SwiftFolder&) = delete;
};

}  // namespace

bool available() { return tool_calls::calls().available && period_link::available(); }
bool runs_here() { return sys::kWindows && available(); }

Built build(const std::vector<SourceText>& sources, const stdfs::path& exe, const LowerOptions& options) {
    if (!available()) return {.log = "this build of CodeBreaker has no C compiler and linker in it"};
    std::string c;
    try {
        c = front::to_c(sources, options);
    } catch (const ParseError& e) {
        return {.log = e.what()};
    }
    const SwiftFolder folder(stdfs::absolute(exe));
    std::string log;
    const std::optional<Bytes> program = swift_object(c, "program", folder.path, log);
    if (!program) return {.log = "the C made of the program does not compile:\n" + log};
    const Bytes* runtime = swift_runtime(folder.path, log);
    if (runtime == nullptr) return {.log = "the Swift runtime does not compile:\n" + log};

    std::string lines = "format windows nt\nruntime console\noption quiet\noption start=_sw_start\noption stack=8m\noption resource=manifest.res\n";
    for (const std::string_view f : kImports) lines += std::format("import '_{}' 'kernel32.dll'.'{}'\n", f, f.substr(0, f.find('@')));
    lines += "file program.obj\nfile runtime.obj\nname program.exe\n";
    MemoryFiles files;
    // (integers of 8 bytes and the like, which the C does not name)
    const Bytes both[] = {*program, *runtime};
    Bytes library;
    if (const std::set<std::string> wanted = library_routines32_missing(both); !wanted.empty()) {
        library = library_routines32_object(wanted);
        lines += "file library.obj\n";
        files.given.emplace_back("library.obj", ByteView(library));
    }
    fs::write_text(folder.path / "program.lnk", lines);
    fs::write_text(folder.path / "manifest.res", manifest_resource());
    files.given.emplace_back("program.obj", ByteView(*program));
    files.given.emplace_back("runtime.obj", ByteView(*runtime));
    const period_link::Run r = period_link::link({"@program.lnk"}, folder.path, {}, &files);
    std::error_code ec;
    if (r.exit_code != 0 || !stdfs::is_regular_file(folder.path / "program.exe", ec)) return {.log = "the program does not link:\n" + r.out + r.err};
    stdfs::rename(folder.path / "program.exe", exe, ec);
    if (ec) return {.log = std::format("{} cannot be written: {}", fs::to_text(exe), ec.message())};
    return {.ok = true};
}

}  // namespace cb::build::swift
