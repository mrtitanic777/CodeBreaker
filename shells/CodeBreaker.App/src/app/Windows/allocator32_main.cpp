// app/Windows/allocator32_main.cpp -- the 32-bit program's allocator (compiled into the programs only, never into a library: operator new/delete
// are replaced for the whole process). The 64-bit programs have allocator_main.cpp, whose 64 GB range a 32-bit program cannot reserve.
//
// Windows XP's heap gives freed memory back to the system at once and asks for it again a moment later: on such a computer CodeBreaker's own process
// took 530,000 page faults for `decompile comctl32.dll` and spent more time in Windows than in its own code. Here:
//
//   up to 32 KB   blocks of a size class, cut from 64 KB slabs. Each slab counts its blocks in use and has its own list of free ones, so one with
//                 nothing in use is known at once and may serve any class next.
//   up to 1 MB    whole 64 KB units. Those freed are kept for the next of their size, 8 MB of them at most.
//   above         the system's heap, which takes them from Windows one by one.
//
// Windows gives out addresses in steps of 64 KB, so a table with one entry for each 64 KB of the 4 GB says what a block belongs to. One lock
// guards all: XP has neither slim locks nor a callback for a thread that ends, and these programs have few threads. CB_MALLOC=1 in the environment turns
// it off (every block malloc's), to tell a memory bug from the allocator's.
#include <windows.h>

#include <bit>
#include <cstdint>
#include <cstdlib>
#include <new>

static_assert(sizeof(void*) == 4, "for 32-bit programs: allocator_main.cpp is the 64-bit ones'");

namespace {

constexpr std::size_t kUnit = std::size_t(64) << 10;
constexpr std::size_t kStep = 16;                         // up to 512 bytes the classes are 16 apart, above that four to a doubling
constexpr std::size_t kFine = 512;
constexpr int kFineClasses = static_cast<int>(kFine / kStep);
constexpr int kClasses = kFineClasses + 4 * 6;            // ... 32 KB
constexpr std::size_t kSlabMost = std::size_t(32) << 10;
constexpr int kMostUnits = 16;                            // the largest block kept when it is freed: 1 MB
constexpr std::size_t kKeptMost = std::size_t(8) << 20;   // freed units kept in all
constexpr std::uint8_t kSpan = 128;                       // in `kind`: a block of kind - kSpan units starts here

struct Block {
    Block* next;
};

// What each 64 KB of the address space holds. (Only the parts of the table that are used take memory.)
struct Unit {
    Block* free;            // a slab's freed blocks
    std::uint16_t used;     // its blocks in use
    std::uint16_t cut;      // its blocks handed out at least once; those behind them were never touched
    std::uint16_t next;     // the class's slabs with room, linked both ways; 0: none (no block is ever in the first 64 KB)
    std::uint16_t previous;
};

Unit g_units[65536];
std::uint8_t g_kind[65536];                 // 0 not ours, 1.. a slab of class kind - 1, kSpan + n
std::uint16_t g_room[kClasses];             // each class's first slab with room
Block* g_kept[kMostUnits + 1];              // freed units, by how many are together
std::size_t g_kept_bytes = 0;
int g_state = 0;                            // 0 not set up, 1 on, -1 off
CRITICAL_SECTION g_lock;                    // (never deleted: blocks are freed after the statics are gone)

struct Locked {
    Locked() { EnterCriticalSection(&g_lock); }
    ~Locked() { LeaveCriticalSection(&g_lock); }
    Locked(const Locked&) = delete;
    Locked& operator=(const Locked&) = delete;
};

std::size_t unit_of(const void* p) { return reinterpret_cast<std::uintptr_t>(p) / kUnit; }
char* address_of(std::size_t unit) { return reinterpret_cast<char*>(unit * kUnit); }

int class_of(std::size_t n) {
    if (n <= kFine) return n == 0 ? 0 : static_cast<int>((n - 1) / kStep);
    const int doubling = 31 - std::countl_zero(static_cast<std::uint32_t>(n - 1));    // 9 for 513..1024
    const std::size_t quarter = std::size_t(1) << (doubling - 2);
    return kFineClasses + (doubling - 9) * 4 + static_cast<int>((n - 1 - (std::size_t(1) << doubling)) / quarter);
}

std::size_t size_of(int c) {
    if (c < kFineClasses) return static_cast<std::size_t>(c + 1) * kStep;
    const int above = c - kFineClasses;
    return (std::size_t(1) << (9 + above / 4)) + (std::size_t(above % 4) + 1) * (std::size_t(1) << (7 + above / 4));
}

void set_up() {   // (the first new: before main, one thread)
    char off[4];
    const DWORD n = GetEnvironmentVariableA("CB_MALLOC", off, sizeof off);
    if (n == 1 && off[0] == '1') {
        g_state = -1;
        return;
    }
    InitializeCriticalSectionAndSpinCount(&g_lock, 1000);
    g_state = 1;
}

// `count` units together, freed ones first. Null: none to be had. (The lock is held, here and below.)
char* take_units(int count) {
    if (Block* const kept = g_kept[count]) {
        g_kept[count] = kept->next;
        g_kept_bytes -= count * kUnit;
        return reinterpret_cast<char*>(kept);
    }
    return static_cast<char*>(VirtualAlloc(nullptr, count * kUnit, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
}

void free_units(char* at, int count) {
    g_kind[unit_of(at)] = 0;
    if (g_kept_bytes + count * kUnit > kKeptMost) {
        VirtualFree(at, 0, MEM_RELEASE);
        return;
    }
    Block* const block = reinterpret_cast<Block*>(at);
    block->next = g_kept[count];
    g_kept[count] = block;
    g_kept_bytes += count * kUnit;
}

void link(std::size_t unit, int c) {
    Unit& u = g_units[unit];
    u.previous = 0;
    u.next = g_room[c];
    if (u.next != 0) g_units[u.next].previous = static_cast<std::uint16_t>(unit);
    g_room[c] = static_cast<std::uint16_t>(unit);
}

void unlink(std::size_t unit, int c) {
    const Unit& u = g_units[unit];
    if (u.next != 0) g_units[u.next].previous = u.previous;
    if (u.previous != 0) g_units[u.previous].next = u.next;
    else g_room[c] = u.next;
}

void* take_block(int c) {
    const std::size_t size = size_of(c);
    if (g_room[c] == 0) {
        char* const slab = take_units(1);
        if (slab == nullptr) return nullptr;
        const std::size_t unit = unit_of(slab);
        g_units[unit] = Unit{};
        g_kind[unit] = static_cast<std::uint8_t>(c + 1);
        link(unit, c);
    }
    const std::size_t unit = g_room[c];
    Unit& u = g_units[unit];
    void* block = u.free;
    if (block != nullptr) u.free = u.free->next;
    else block = address_of(unit) + size * u.cut++;
    ++u.used;
    if (u.free == nullptr && (u.cut + 1u) * size > kUnit) unlink(unit, c);
    return block;
}

void free_block(void* p, std::size_t unit, int c) {
    const std::size_t size = size_of(c);
    Unit& u = g_units[unit];
    const bool full = u.free == nullptr && (u.cut + 1u) * size > kUnit;
    Block* const block = static_cast<Block*>(p);
    block->next = u.free;
    u.free = block;
    --u.used;
    if (full) link(unit, c);
    if (u.used == 0 && (u.next != 0 || u.previous != 0)) {   // (a class's only slab with room stays: its next block comes soon)
        unlink(unit, c);
        free_units(address_of(unit), 1);
    }
}

void* alloc(std::size_t n) {
    if (g_state == 0) set_up();
    if (g_state > 0 && n <= kMostUnits * kUnit) {
        const Locked lock;
        if (n <= kSlabMost) {
            if (void* const block = take_block(class_of(n))) return block;
        } else {
            const int count = static_cast<int>((n + kUnit - 1) / kUnit);
            if (char* const at = take_units(count)) {
                g_kind[unit_of(at)] = static_cast<std::uint8_t>(kSpan + count);
                return at;
            }
        }
    }
    return std::malloc(n != 0 ? n : 1);
}

void release(void* p) {
    if (p == nullptr) return;
    const std::size_t unit = unit_of(p);
    const std::uint8_t kind = g_kind[unit];   // (no lock: it does not change while a block of the unit is in use)
    if (kind == 0) {
        std::free(p);
        return;
    }
    const Locked lock;
    if (kind > kSpan) free_units(static_cast<char*>(p), kind - kSpan);
    else free_block(p, unit, kind - 1);
}

void* alloc_or_throw(std::size_t n) {
    for (;;) {
        if (void* const p = alloc(n)) return p;
        const std::new_handler handler = std::get_new_handler();
        if (handler == nullptr) throw std::bad_alloc();
        handler();
    }
}

}  // namespace

void* operator new(std::size_t n) { return alloc_or_throw(n); }
void* operator new[](std::size_t n) { return alloc_or_throw(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept { return alloc(n); }
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept { return alloc(n); }
void operator delete(void* p) noexcept { release(p); }
void operator delete[](void* p) noexcept { release(p); }
void operator delete(void* p, std::size_t) noexcept { release(p); }
void operator delete[](void* p, std::size_t) noexcept { release(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { release(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { release(p); }
