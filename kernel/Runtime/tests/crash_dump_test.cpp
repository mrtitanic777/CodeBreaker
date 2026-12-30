// core/crash_dump.hpp: a crash in code made while running, which the filter for unhandled exceptions is not told of; and what is no crash. cb-unity: alone (windows.h)
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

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
#include "core/unicorn_api.hpp"

namespace {

constexpr const char* kCrashDumpFolder = "CB_TEST_CRASH_DUMP_FOLDER";   // set: this is the program that is to crash

std::atomic<int> g_crash_dump_faults = 0;

LONG CALLBACK count_faults(EXCEPTION_POINTERS* pointers) {
    if (pointers->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION) ++g_crash_dump_faults;
    return EXCEPTION_CONTINUE_SEARCH;
}

// An engine that translates so much that its buffer, which is committed by the faults of the first writes to it, grows a few times.
void run_an_engine() {
    namespace unicorn = cb::emu::unicorn;
    constexpr std::uint64_t kCode = 0x100000;
    std::vector<unsigned char> code;
    for (int i = 0; i < 100'000; ++i) code.insert(code.end(), {0xEB, 0x00});   // jmp to the next one: a block each
    const auto& u = unicorn::api();
    const unicorn::Handle engine(UC_ARCH_X86, UC_MODE_32);
    unicorn::check(u.uc_mem_map(engine.get(), kCode, 0x100000, UC_PROT_ALL), "map");
    unicorn::check(u.uc_mem_write(engine.get(), kCode, code.data(), code.size()), "write");
    unicorn::check(u.uc_emu_start(engine.get(), kCode, kCode + code.size(), 0, 0), "run");
}

void crash_in_made_code(const std::filesystem::path& folder) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    cb::write_crashes_to(folder);
    // a crash that is dealt with leaves nothing (where this is not so the program does not crash, which the one that started it sees)
    if (cb::run_guarded([](void*) { *static_cast<int* volatile>(nullptr) = 1; }, nullptr) != 0xC0000005u || !std::filesystem::is_empty(folder)) return;
    // nor do the faults an engine commits its memory by, also of one opened later
    (void)cb::emu::unicorn::api();   // (its handler, asked first, goes behind the one that counts)
    PVOID const counter = AddVectoredExceptionHandler(1, count_faults);
    for (int i = 0; i < 3; ++i) run_an_engine();
    RemoveVectoredExceptionHandler(counter);
    if ((g_crash_dump_faults < 6 && !cb::emu::unicorn::is_own()) || !std::filesystem::is_empty(folder)) return;
    // push rbp; push rbx; push rsi; sub rsp, 488h; xor eax, eax; mov [rax], eax
    constexpr unsigned char kCode[] = {0x55, 0x53, 0x56, 0x48, 0x81, 0xEC, 0x88, 0x04, 0, 0, 0x31, 0xC0, 0x89, 0x00};
    void* const room = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (room == nullptr) return;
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
