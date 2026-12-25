// cb-unity: alone (the Windows headers' macros)
// core/process_memory.cpp -- see process_memory.hpp.
#include "core/process_memory.hpp"

#include <cstdint>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <psapi.h>
#ifdef _MSC_VER
#pragma comment(lib, "psapi.lib")
#endif
#else
#include <sys/mman.h>
#endif

namespace cb::process_memory {

#ifdef _WIN32

char* reserve(std::size_t bytes) { return static_cast<char*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE, PAGE_NOACCESS)); }

bool use(char* at, std::size_t bytes) { return VirtualAlloc(at, bytes, MEM_COMMIT, PAGE_READWRITE) != nullptr; }

long long held() {
    PROCESS_MEMORY_COUNTERS_EX counters = {};
    if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters))) return -1;
    return static_cast<long long>(counters.PrivateUsage);
}

void set_ceiling(unsigned long long bytes) {
    const HANDLE job = CreateJobObjectW(nullptr, nullptr);   // (kept: the limit is its)
    if (job == nullptr) return;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_MEMORY;
    limits.ProcessMemoryLimit = static_cast<SIZE_T>(bytes);
    if (SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) AssignProcessToJobObject(job, GetCurrentProcess());
}

#else

char* reserve(std::size_t bytes) {
    // (Windows gives a multiple of kPlace by itself; here a place more is asked for and the range begins inside it)
    void* const got = mmap(nullptr, bytes + kPlace, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (got == MAP_FAILED) return nullptr;
    const auto at = reinterpret_cast<std::uintptr_t>(got);
    return static_cast<char*>(got) + (kPlace - at % kPlace) % kPlace;
}

bool use(char* at, std::size_t bytes) { return mprotect(at, bytes, PROT_READ | PROT_WRITE) == 0; }

long long held() { return -1; }

void set_ceiling(unsigned long long) {}

#endif

}  // namespace cb::process_memory
