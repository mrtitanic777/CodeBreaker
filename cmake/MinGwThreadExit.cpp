// MinGW's thread_local variables, destroyed in time. MinGW keeps a thread's variables in memory that a pthread key's destructor frees
// (libgcc's emutls), and destroys the objects in them from a TLS callback of the C runtime (mingw-w64's tls_atexit.c), which Windows
// calls after that: every destructor of a thread_local then reads freed memory. This __cxa_thread_atexit (put in the runtime's place
// by the linker's --wrap, see CbBuildSettings.cmake) runs them from a pthread key of its own, made after libgcc's: winpthreads calls
// the keys' destructors from the last key made to the first.
#include <pthread.h>

#include <cstdlib>

namespace {

struct Entry {
    void(__thiscall* destroy)(void*);
    void* object;
    Entry* next;
};

thread_local volatile int t_first;   // (its first use makes libgcc's key)
pthread_key_t g_key;
pthread_t g_main;

void run(void* list) {
    for (auto* entry = static_cast<Entry*>(list); entry != nullptr;) {
        Entry* const next = entry->next;
        entry->destroy(entry->object);
        std::free(entry);
        entry = next;
    }
}

// (the main thread ends by exit, which runs no key's destructor)
void run_mains() {
    if (!pthread_equal(pthread_self(), g_main)) return;
    void* const list = pthread_getspecific(g_key);
    pthread_setspecific(g_key, nullptr);
    run(list);
}

__attribute__((constructor(101))) void make_key() {
    t_first = 1;
    if (pthread_key_create(&g_key, run) != 0) std::abort();
    g_main = pthread_self();
}

}  // namespace

extern "C" int __wrap___cxa_thread_atexit(void(__thiscall* destroy)(void*), void* object, void*) {
    auto* const entry = static_cast<Entry*>(std::malloc(sizeof(Entry)));
    if (entry == nullptr) return -1;
    void* const first = pthread_getspecific(g_key);
    if (first == nullptr && pthread_equal(pthread_self(), g_main)) std::atexit(run_mains);
    *entry = {destroy, object, static_cast<Entry*>(first)};
    return pthread_setspecific(g_key, entry);
}
