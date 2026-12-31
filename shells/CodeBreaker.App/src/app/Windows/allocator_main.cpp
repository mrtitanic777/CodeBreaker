// app/Windows/allocator_main.cpp -- the plain program's allocator for small blocks (compiled into the programs only, never into a library:
// operator new/delete are replaced for the whole process, so this file is named _main to stay out of the cb_app library and is listed on the
// executable's own source line, CMakeLists.txt).
//
// operator new / delete of up to 512 bytes come from free lists by size class (16-byte steps), each thread keeping its own, carved from 64 KB
// slabs of one reserved address range; larger blocks, and any block not from that range, are malloc's and free's. When a good part of what
// was taken has come back, the slabs with nothing in use in them are given back to Windows, and serve any class after that: a step's memory
// was otherwise its classes' for as long as the program ran (`decompile mfc40.dll` held 145 MB of an analysis it was done with). A thread that ends gives
// its lists back to the shared ones (a fiber-local slot's callback): while a check judges, threads start and end several times a second,
// and the blocks such a thread held were lost with it -- judging kernel32 grew to 2.5 GB that way (270 MB with CB_MALLOC=1), ntdll to
// 6.8 GB. The command layers allocate
// small strings, vectors and tree nodes at every turn, and measured on `decompile kernel32.dll` the process heap (RtlAllocateHeap / RtlFreeHeap)
// was over a quarter of the program's time; with this the program's allocation cost is a small part of its time. CB_MALLOC=1 in the environment turns it off (every block malloc's), to tell a memory
// bug from the allocator's.
#include <windows.h>
#include <xmmintrin.h>   // _mm_prefetch

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>

// The one CodeBreaker.exe runs the decompiler engine in the same process, whose limits need to know what its threads hold.
#ifdef CB_ENGINE_INSIDE
#include "decompile/engine/governor_account.hh"
#endif

// MinGW's GCC emulates thread_local: a thread's copy is heap memory that is freed as the thread ends, before the slot's
// callback reads it. There the cache is this file's own memory, found through the slot itself.
#if defined(__MINGW32__)
#define CB_CACHE_IN_SLOT 1
#else
#define CB_CACHE_IN_SLOT 0
#endif

namespace {

constexpr size_t kMax = 512;                     // largest pooled block
constexpr size_t kStep = 16;
constexpr int kClasses = (int)(kMax / kStep);    // 16, 32, ... 512
constexpr size_t kSlab = size_t(64) << 10;       // all of one class; committed, and given back, at a time
constexpr size_t kPage = size_t(4) << 10;        // of the table of slabs, committed as the slabs come (one for each 256 MB)
constexpr uint8_t kVacant = 0xFF;                // (in that table: a slab given back)
constexpr size_t kLeast = size_t(16) << 20;      // free memory beyond what the last look left, before the slabs are looked through again (or a quarter of all, if that is more)
constexpr size_t kRange = size_t(64) << 30;      // address space reserved once
constexpr int kBatch = 64;                       // blocks a thread takes or gives back at a time
constexpr int kKeep = 2048;                      // a thread's list beyond this goes back to the shared one (the commands are one busy thread; 2048 per class keeps a whole fact tree's churn off the shared list without a list so long its blocks are cold)

struct Block { Block* next; };

char* g_base = nullptr;                          // the reserved range (null: not set up, or off)
char* g_top = nullptr;                           // next slab not yet committed
uint8_t* g_class = nullptr;                      // the class of each slab (index by (p - base) / kSlab)
size_t g_vacant = 0;                             // the slabs given back
size_t g_look = kLeast;                          // the free memory at which the slabs are looked through
int g_state = 0;                                 // 0 not set up, 1 on, -1 off
SRWLOCK g_lock = SRWLOCK_INIT;                   // (a plain lock: no destructor, so a thread may end after the statics are gone)
DWORD g_fls = FLS_OUT_OF_INDEXES;                // the slot whose callback gives an ending thread's lists back

struct Locked {
    Locked() { AcquireSRWLockExclusive(&g_lock); }
    ~Locked() { ReleaseSRWLockExclusive(&g_lock); }
    Locked(const Locked&) = delete;
    Locked& operator=(const Locked&) = delete;
};

struct Shared {
    Block* list[kClasses];
    char* bump[kClasses];
    char* bump_end[kClasses];
    size_t free_bytes;                           // in the lists
};
Shared g_shared;

// (plain data: no constructor or destructor runs for it, so new and delete work before main and after a
// thread's own destructors; what a thread holds when it ends is given back by give_all, the slot's callback)
struct Cache {
    Block* list[kClasses];
    int count[kClasses];
    bool registered;                             // its address is in the thread's slot
};
#if !CB_CACHE_IN_SLOT
thread_local Cache t_cache;
#endif

// An ending thread's lists, onto the shared ones.
void WINAPI give_all(void* data) {
    Cache* t = static_cast<Cache*>(data);
    if (t == nullptr) return;
    Locked l;
    for (int c = 0; c < kClasses; ++c) {
        g_shared.free_bytes += (size_t)t->count[c] * (size_t)(c + 1) * kStep;
        while (Block* b = t->list[c]) {
            t->list[c] = b->next;
            b->next = g_shared.list[c];
            g_shared.list[c] = b;
        }
        t->count[c] = 0;
    }
#if CB_CACHE_IN_SLOT
    HeapFree(GetProcessHeap(), 0, t);
#endif
}

// The calling thread's cache; null: none to be had.
inline Cache* thread_cache() {
#if CB_CACHE_IN_SLOT
    const DWORD error = GetLastError();          // (FlsGetValue clears it, and a delete may stand between a call and its GetLastError)
    Cache* t = static_cast<Cache*>(FlsGetValue(g_fls));
    if (t == nullptr) {
        t = static_cast<Cache*>(HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(Cache)));
        if (t != nullptr && !FlsSetValue(g_fls, t)) {
            HeapFree(GetProcessHeap(), 0, t);
            t = nullptr;
        }
        if (t != nullptr) t->registered = true;
    }
    SetLastError(error);
    return t;
#else
    return &t_cache;
#endif
}

// The thread's cache put in its slot, once: its lists go back when it ends.
inline void register_thread(Cache& t) {
    if (t.registered || g_fls == FLS_OUT_OF_INDEXES) return;
    t.registered = FlsSetValue(g_fls, &t) != 0;
}

void set_up() {
    // (the first new: before main, one thread)
    char e[8];
    size_t n = 0;
    if (getenv_s(&n, e, sizeof e, "CB_MALLOC") == 0 && n > 1 && e[0] == '1') {
        g_state = -1;
        return;
    }
    char* base = (char*)VirtualAlloc(nullptr, kRange, MEM_RESERVE, PAGE_NOACCESS);
    uint8_t* cls = (uint8_t*)VirtualAlloc(nullptr, kRange / kSlab, MEM_RESERVE, PAGE_NOACCESS);
    if (!base || !cls) {
        g_state = -1;
        return;
    }
    g_fls = FlsAlloc(&give_all);
#if CB_CACHE_IN_SLOT
    if (g_fls == FLS_OUT_OF_INDEXES) {           // (no slot, no caches)
        g_state = -1;
        return;
    }
#endif
    g_class = cls;
    g_base = g_top = base;
    g_state = 1;
}

inline int class_of(size_t n) { return n ? (int)((n - 1) / kStep) : 0; }

// A slab for class c, committed: one that was given back, or the next of the range. Null: none to be had. (The lock is held.)
char* new_slab(int c) {
    char* slab = g_top;
    if (g_vacant != 0) {
        const void* at = memchr(g_class, kVacant, (size_t)(g_top - g_base) / kSlab);
        if (at != nullptr) slab = g_base + (size_t)((const uint8_t*)at - g_class) * kSlab;
    }
    const size_t index = (size_t)(slab - g_base) / kSlab;
    if (slab == g_top) {
        if (g_top + kSlab > g_base + kRange) return nullptr;
        if (index % kPage == 0 && !VirtualAlloc(g_class + index, kPage, MEM_COMMIT, PAGE_READWRITE)) return nullptr;
    }
    if (!VirtualAlloc(slab, kSlab, MEM_COMMIT, PAGE_READWRITE)) return nullptr;
    if (slab == g_top) g_top += kSlab;
    else --g_vacant;
    g_class[index] = (uint8_t)c;
    return slab;
}

// The slabs all of whose blocks are in the shared lists are given back. (The lock is held.) A block in some thread's own list counts as in use.
void give_slabs_back() {
    const size_t slabs = (size_t)(g_top - g_base) / kSlab;
    uint16_t* const free_in = (uint16_t*)VirtualAlloc(nullptr, slabs * sizeof(uint16_t), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (free_in == nullptr) return;
    for (int c = 0; c < kClasses; ++c)
        for (Block* b = g_shared.list[c]; b != nullptr; b = b->next) ++free_in[(size_t)((char*)b - g_base) / kSlab];
    for (int c = 0; c < kClasses; ++c) {
        const size_t size = (size_t)(c + 1) * kStep, whole = kSlab / size;
        Block** at = &g_shared.list[c];
        for (Block* b = *at; b != nullptr; b = b->next) {
            if (free_in[(size_t)((char*)b - g_base) / kSlab] == whole) {
                g_shared.free_bytes -= size;
                continue;
            }
            *at = b;
            at = &b->next;
        }
        *at = nullptr;
    }
    for (size_t i = 0; i < slabs; ++i) {
        const int c = g_class[i];
        if (c == kVacant || free_in[i] != kSlab / ((size_t)(c + 1) * kStep)) continue;
        char* const slab = g_base + i * kSlab;
        if (g_shared.bump_end[c] == slab + kSlab) g_shared.bump[c] = g_shared.bump_end[c] = nullptr;   // (used up: every block of it was handed out once)
        VirtualFree(slab, kSlab, MEM_DECOMMIT);
        g_class[i] = kVacant;
        ++g_vacant;
    }
    VirtualFree(free_in, 0, MEM_RELEASE);
    const size_t quarter = (slabs - g_vacant) * kSlab / 4;
    g_look = g_shared.free_bytes + (quarter > kLeast ? quarter : kLeast);
}

// blocks for this thread's list of class c (the shared list first, then new memory); false: none to be had
bool refill(Cache& t, int c) {
    register_thread(t);
    Locked l;
    Shared& s = g_shared;
    int got = 0;
    while (s.list[c] && got < kBatch) {
        Block* b = s.list[c];
        s.list[c] = b->next;
        b->next = t.list[c];
        t.list[c] = b;
        got++;
    }
    const size_t size = (size_t)(c + 1) * kStep;
    if (got) {
        t.count[c] += got;
        s.free_bytes -= (size_t)got * size;
        return true;
    }
    if (!s.bump[c] || s.bump[c] + size > s.bump_end[c]) {
        char* const slab = new_slab(c);
        if (slab == nullptr) return false;
        s.bump[c] = slab;
        s.bump_end[c] = slab + kSlab;
    }
    for (; got < kBatch && s.bump[c] + size <= s.bump_end[c]; got++) {
        Block* b = (Block*)s.bump[c];
        s.bump[c] += size;
        b->next = t.list[c];
        t.list[c] = b;
    }
    t.count[c] += got;
    return true;
}

void give_back(Cache& t, int c) {
    Locked l;
    for (int i = 0; i < kBatch && t.list[c]; i++) {
        Block* b = t.list[c];
        t.list[c] = b->next;
        b->next = g_shared.list[c];
        g_shared.list[c] = b;
        g_shared.free_bytes += (size_t)(c + 1) * kStep;
        t.count[c]--;
    }
    if (g_shared.free_bytes >= g_look) give_slabs_back();
}

inline void* alloc(size_t n) {
    if (n <= kMax) {
        if (g_state == 0) set_up();
        if (g_state > 0) {
            int c = class_of(n);
            Cache* const own = thread_cache();
            if (own == nullptr) return malloc(n ? n : 1);
            Cache& t = *own;
            Block* b = t.list[c];
            if (!b && refill(t, c)) b = t.list[c];
            if (b) {
                t.list[c] = b->next;
                _mm_prefetch(reinterpret_cast<const char*>(t.list[c]), _MM_HINT_T0);   // the next block of this class is the next new's first touch: have it in cache (the top self-time of `decompile kernel32.dll` was this load missing)
                t.count[c]--;
                return b;
            }
        }
    }
    return malloc(n ? n : 1);
}

inline void release(void* p) {
    if (!p) return;
    char* q = (char*)p;
    if (g_base && q >= g_base && q < g_base + kRange) {   // (the whole range: a slab another thread just made is in it)
        int c = g_class[(size_t)(q - g_base) / kSlab];
        Cache* const own = thread_cache();
        if (own == nullptr) return;              // (out of memory: the block is lost, not handed to the wrong heap)
        Cache& t = *own;
        if (t.count[c] == 0) register_thread(t);   // (a thread that only frees: its blocks go back too)
        Block* b = (Block*)p;
        b->next = t.list[c];
        t.list[c] = b;
        if (++t.count[c] > kKeep) give_back(t, c);
        return;
    }
    free(p);
}

#ifdef CB_ENGINE_INSIDE
// How large a block is: its class, or what the heap says.
inline long long size_of(void* p) {
    char* const q = (char*)p;
    if (g_base && q >= g_base && q < g_base + kRange) return (long long)(g_class[(size_t)(q - g_base) / kSlab] + 1) * (long long)kStep;
    return (long long)_msize(p);
}
inline bool is_counted() { return governor::counts_all || governor::analysing; }
#endif

void* counted_alloc(size_t n) {
#ifdef CB_ENGINE_INSIDE
    if (is_counted()) {
        if (n > governor::kBig && governor::refuse(n)) return nullptr;
        void* const p = alloc(n);
        if (p) governor::count(size_of(p));
        return p;
    }
#endif
    return alloc(n);
}

void counted_release(void* p) {
#ifdef CB_ENGINE_INSIDE
    if (p && is_counted()) governor::count(-size_of(p));
#endif
    release(p);
}

void* alloc_or_throw(size_t n) {
    for (;;) {
        if (void* p = counted_alloc(n)) return p;
        std::new_handler h = std::get_new_handler();
        if (!h) throw std::bad_alloc();
        h();
    }
}

}  // namespace

void* operator new(size_t n) { return alloc_or_throw(n); }
void* operator new[](size_t n) { return alloc_or_throw(n); }
void* operator new(size_t n, const std::nothrow_t&) noexcept { return counted_alloc(n); }
void* operator new[](size_t n, const std::nothrow_t&) noexcept { return counted_alloc(n); }
void operator delete(void* p) noexcept { counted_release(p); }
void operator delete[](void* p) noexcept { counted_release(p); }
void operator delete(void* p, size_t) noexcept { counted_release(p); }
void operator delete[](void* p, size_t) noexcept { counted_release(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { counted_release(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { counted_release(p); }
