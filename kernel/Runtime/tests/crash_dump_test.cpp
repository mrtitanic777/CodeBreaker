// core/crash_dump.hpp: a crash in code made while running, which the filter for unhandled exceptions is not told of. cb-unity: alone (windows.h)
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
#include <cstring>
#include <filesystem>
#include <string>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "core/crash_dump.hpp"
#include "core/crash_guard.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/testing.hpp"

namespace {

constexpr const char* kCrashDumpFolder = "CB_TEST_CRASH_DUMP_FOLDER";   // set: this is the program that is to crash

void crash_in_made_code(const std::filesystem::path& folder) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    cb::write_crashes_to(folder);
    // a crash that is dealt with leaves nothing
    CB_CHECK_EQ(cb::run_guarded([](void*) { *static_cast<int* volatile>(nullptr) = 1; }, nullptr), 0xC0000005u);
    CB_CHECK(std::filesystem::is_empty(folder));
    // push rbp; push rbx; push rsi; sub rsp, 488h; xor eax, eax; mov [rax], eax
    constexpr unsigned char kCode[] = {0x55, 0x53, 0x56, 0x48, 0x81, 0xEC, 0x88, 0x04, 0, 0, 0x31, 0xC0, 0x89, 0x00};
    void* const room = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    CB_CHECK(room != nullptr);
    std::memcpy(room, kCode, sizeof kCode);
    reinterpret_cast<void (*)()>(room)();
}

CB_TEST("core.crash_dump.a_crash_in_made_code_is_written", [] {
    if (const auto folder = cb::env::get(kCrashDumpFolder)) return crash_in_made_code(cb::fs::from_text(*folder));
    const cb::fs::ScopedTempDir folder;
    wchar_t program[MAX_PATH] = {};
    CB_CHECK(GetModuleFileNameW(nullptr, program, MAX_PATH) < MAX_PATH);
    const auto ended = cb::process::run({.argv = {cb::fs::to_text(std::filesystem::path(program)), "--filter", "core.crash_dump"},
                                         .env = {{kCrashDumpFolder, cb::fs::to_text(folder.path())}}});
    CB_CHECK_EQ(ended.exit_code, 0xC0000005u);
    std::string said;
    bool dumped = false;
    for (const auto& file : std::filesystem::directory_iterator(folder.path())) {
        if (file.path().extension() == ".txt") said = cb::fs::read_text(file.path());
        dumped = dumped || (file.path().extension() == ".dmp" && file.file_size() > 0);
    }
    CB_CHECK(dumped);
    CB_CHECK(said.find("0xC0000005, writing 0x0") != std::string::npos);
});

}  // namespace
#endif
