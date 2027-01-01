// heap_note.hpp -- who holds the memory, noted inside the program. flame_link.ps1 compiles it into the profiling copies' own allocators only
// (allocator_main.cpp, governor.cc); no shipped program has it. Every 256 KB or so of what is allocated, one block is sampled with its call
// stack and stands for that much; it is live until it is freed. What was live at the highest point is kept, and all that was ever allocated. The
// tables are in a file mapped into memory, FLAME_HEAP\heap-PID-MODULE.bin, so they outlive a program that is ended from outside.
#pragma once

#include <windows.h>
#include <winioctl.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace heap_note {

constexpr std::uint32_t kStacks = 1 << 16, kFrames = 62, kLive = 1 << 18, kFilter = 1 << 22;
constexpr double kEvery = 256 * 1024;

struct Stack {
    std::uint32_t hash, frames;
    std::int64_t live, peak, total;
    std::uint64_t pc[kFrames];
};
struct Live {
    const void* block;
    std::uint32_t stack;
    std::int64_t weight;
};
struct Table {
    std::uint32_t magic, pid;
    std::uint64_t base;                  // the module these are the allocations of
    std::int64_t live, peak, total, lost;
    std::uint32_t count, unused;         // the stacks there are
    Stack stacks[kStacks];
};

inline Table* table = nullptr;
inline std::uint32_t* places = nullptr;  // by hash: a stack's number and one
inline Live* lives = nullptr;            // open addressing; block 1: one that was taken out
inline std::uint8_t* filter = nullptr;   // how many live samples have this hash: a block with none is not looked up
inline SRWLOCK lock = SRWLOCK_INIT;
inline INIT_ONCE once = INIT_ONCE_STATIC_INIT;
inline thread_local double left = 0;
inline thread_local std::uint32_t dice = 0;

extern "C" IMAGE_DOS_HEADER __ImageBase;

inline BOOL CALLBACK begin(PINIT_ONCE, PVOID, PVOID*) {
    char folder[MAX_PATH], self[MAX_PATH], path[2 * MAX_PATH];
    const DWORD n = GetEnvironmentVariableA("FLAME_HEAP", folder, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return TRUE;
    GetModuleFileNameA(reinterpret_cast<HMODULE>(&__ImageBase), self, MAX_PATH);
    const char* name = self;
    for (const char* p = self; *p != 0; ++p)
        if (*p == '\\') name = p + 1;
    std::snprintf(path, sizeof path, "%s\\heap-%lu-%s.bin", folder, GetCurrentProcessId(), name);
    const HANDLE file = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return TRUE;
    DWORD got = 0;
    DeviceIoControl(file, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &got, nullptr);
    const HANDLE map = CreateFileMappingA(file, nullptr, PAGE_READWRITE, 0, sizeof(Table), nullptr);
    if (map == nullptr) return TRUE;
    lives = static_cast<Live*>(VirtualAlloc(nullptr, kLive * sizeof(Live), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    places = static_cast<std::uint32_t*>(VirtualAlloc(nullptr, 2 * kStacks * sizeof(std::uint32_t), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    filter = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, kFilter, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Table* const t = static_cast<Table*>(MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, 0));
    if (t == nullptr || lives == nullptr || places == nullptr || filter == nullptr) return TRUE;
    t->pid = GetCurrentProcessId();
    t->base = reinterpret_cast<std::uint64_t>(&__ImageBase);
    t->magic = 0x4E4F5445;
    table = t;
    return TRUE;
}

inline std::uint32_t hash_of(const void* p) { return static_cast<std::uint32_t>((reinterpret_cast<std::uint64_t>(p) >> 4) * 0x9E3779B97F4A7C15ull >> 32); }

inline double next_gap() {
    if (dice == 0) dice = GetCurrentThreadId() * 2654435761u | 1;
    dice ^= dice << 13, dice ^= dice >> 17, dice ^= dice << 5;
    return -std::log((dice >> 1) / 2147483648.0 + 1e-10) * kEvery;
}

__declspec(noinline) inline void sample(const void* p, std::size_t n) {
    InitOnceExecuteOnce(&once, &begin, nullptr, nullptr);
    const bool first = dice == 0;
    left = next_gap();
    if (first || table == nullptr) return;   // (a thread's first block only starts its count)
    void* pc[kFrames];
    ULONG h = 0;
    const std::uint32_t frames = RtlCaptureStackBackTrace(2, kFrames, pc, &h);
    if (h == 0) h = 1;
    const std::int64_t weight = static_cast<std::int64_t>(static_cast<double>(n) / (1 - std::exp(-static_cast<double>(n) / kEvery)));
    AcquireSRWLockExclusive(&lock);
    std::uint32_t slot = h % (2 * kStacks);
    while (places[slot] != 0 && table->stacks[places[slot] - 1].hash != h) slot = (slot + 1) % (2 * kStacks);
    std::uint32_t at = hash_of(p) % kLive, looked = 0;
    while (lives[at].block > reinterpret_cast<void*>(1) && looked < 4096) at = (at + 1) % kLive, ++looked;
    if ((places[slot] == 0 && table->count == kStacks) || looked == 4096) {
        table->lost += weight;
    } else {
        if (places[slot] == 0) places[slot] = ++table->count;
        const std::uint32_t s = places[slot] - 1;
        Stack& k = table->stacks[s];
        if (k.hash == 0) {
            k.hash = h;
            k.frames = frames;
            for (std::uint32_t i = 0; i < frames; ++i) k.pc[i] = reinterpret_cast<std::uint64_t>(pc[i]);
        }
        k.live += weight, k.total += weight;
        table->live += weight, table->total += weight;
        lives[at] = {p, s, weight};
        std::uint8_t& f = filter[hash_of(p) % kFilter];
        if (f != 255) ++f;
        if (table->live > table->peak + table->peak / 50 + (1 << 20)) {   // (a new highest point, to 2%)
            for (std::uint32_t i = 0; i < table->count; ++i) table->stacks[i].peak = table->stacks[i].live;
            table->peak = table->live;
        }
    }
    ReleaseSRWLockExclusive(&lock);
}

inline void* made(void* p, std::size_t n) {
    left -= static_cast<double>(n);
    if (left <= 0 && p != nullptr) sample(p, n != 0 ? n : 1);
    return p;
}

__declspec(noinline) inline void take_out(const void* p) {
    AcquireSRWLockExclusive(&lock);
    std::uint32_t at = hash_of(p) % kLive, looked = 0;
    while (lives[at].block != nullptr && lives[at].block != p && looked < 4096) at = (at + 1) % kLive, ++looked;
    if (lives[at].block == p) {
        table->stacks[lives[at].stack].live -= lives[at].weight;
        table->live -= lives[at].weight;
        lives[at].block = reinterpret_cast<void*>(1);
        std::uint8_t& f = filter[hash_of(p) % kFilter];
        if (f != 255) --f;
    }
    ReleaseSRWLockExclusive(&lock);
}

inline void gone(const void* p) {
    if (filter != nullptr && p != nullptr && table != nullptr && filter[hash_of(p) % kFilter] != 0) take_out(p);
}

}  // namespace heap_note
