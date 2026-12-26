// app/Windows/allocator_main.cpp -- the plain program's allocator for small blocks (compiled into the programs only, never into a library:
// operator new/delete are replaced for the whole process, so this file is named _main to stay out of the cb_app library and is listed on the
// executable's own source line, CMakeLists.txt).
//
// operator new / delete of up to 512 bytes come from free lists by size class (16-byte steps), each thread keeping its own, carved from 1 MB
// slabs of one reserved address range; larger blocks, and any block not from that range, are malloc's and free's. A thread that ends gives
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
#include <new>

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
constexpr size_t kSlab = size_t(1) << 20;        // all of one class; committed at a time, but for a class's first
constexpr size_t kFirst = size_t(64) << 10;      // what is committed of a class's first slab until it is used up (32 classes: 2 MB for a small command, not 32)
constexpr size_t kRange = size_t(64) << 30;      // address space reserved once
constexpr int kBatch = 64;                       // blocks a thread takes or gives back at a time
constexpr int kKeep = 2048;                      // a thread's list beyond this goes back to the shared one (the commands are one busy thread; 2048 per class keeps a whole fact tree's churn off the shared list without a list so long its blocks are cold)

struct Block { Block* next; };

char* g_base = nullptr;                          // the reserved range (null: not set up, or off)
char* g_top = nullptr;                           // next slab not yet committed
uint8_t* g_class = nullptr;                      // the class of each slab (index by (p - base) / kSlab)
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
    uint8_t* cls = (uint8_t*)VirtualAlloc(nullptr, kRange / kSlab, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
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
    if (got) {
        t.count[c] += got;
        return true;
    }
    size_t size = (size_t)(c + 1) * kStep;
    if (s.bump[c] && s.bump[c] + size > s.bump_end[c]) {
        const size_t used = (size_t)(s.bump_end[c] - g_base) % kSlab;   // (0: the slab is committed to its end)
        if (used != 0 && VirtualAlloc(s.bump_end[c], kSlab - used, MEM_COMMIT, PAGE_READWRITE)) s.bump_end[c] += kSlab - used;
    }
    if (s.bump[c] + size > s.bump_end[c] || !s.bump[c]) {
        if (g_top + kSlab > g_base + kRange) return false;
        const size_t now = s.bump[c] ? kSlab : kFirst;
        if (!VirtualAlloc(g_top, now, MEM_COMMIT, PAGE_READWRITE)) return false;
        g_class[(size_t)(g_top - g_base) / kSlab] = (uint8_t)c;
        s.bump[c] = g_top;
        s.bump_end[c] = g_top + now;
        g_top += kSlab;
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
        t.count[c]--;
    }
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

void* alloc_or_throw(size_t n) {
    for (;;) {
        if (void* p = alloc(n)) return p;
        std::new_handler h = std::get_new_handler();
        if (!h) throw std::bad_alloc();
        h();
    }
}

}  // namespace

void* operator new(size_t n) { return alloc_or_throw(n); }
void* operator new[](size_t n) { return alloc_or_throw(n); }
void* operator new(size_t n, const std::nothrow_t&) noexcept { return alloc(n); }
void* operator new[](size_t n, const std::nothrow_t&) noexcept { return alloc(n); }
void operator delete(void* p) noexcept { release(p); }
void operator delete[](void* p) noexcept { release(p); }
void operator delete(void* p, size_t) noexcept { release(p); }
void operator delete[](void* p, size_t) noexcept { release(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { release(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { release(p); }
