/* exit _exit _cexit _c_exit atexit _onexit: the end of the program */
#include <stdlib.h>
#include "library.h"

void __cdecl _lib_end_first(void);
void __cdecl _lib_end_last(void);

/* The functions to call, the last one first; each is of one of the two kinds. C promises room for 32; more are in blocks
   from the heap. */
struct entry {
    function plain;
    _onexit_t with_result;
};
struct block {
    struct block *before;
    int count;
    struct entry entries[32];
};
static struct block first, *last = &first;
static long lock;

static int add(function plain, _onexit_t with_result) {
    struct block *into;
    struct entry *entry;
    _sys_lock(&lock);
    into = last;
    if (into->count == sizeof(into->entries) / sizeof(into->entries[0])) {
        into = malloc(sizeof(struct block));
        if (into == 0) {
            _sys_unlock(&lock);
            return 0;
        }
        into->before = last;
        into->count = 0;
        last = into;
    }
    entry = &into->entries[into->count++];
    entry->plain = plain;
    entry->with_result = with_result;
    _sys_unlock(&lock);
    return 1;
}

_onexit_t __cdecl _onexit(_onexit_t f) { return add(0, f) ? f : 0; }

int __cdecl atexit(void (__cdecl *f)(void)) { return add(f, 0) ? 0 : -1; }

/* Each once: one that is added by another while they run is run, too. */
static void call_them(void) {
    for (;;) {
        struct entry entry = {0, 0};
        _sys_lock(&lock);
        while (last->count == 0 && last->before != 0) {
            struct block *empty = last;
            last = last->before;
            free(empty);
        }
        if (last->count != 0) entry = last->entries[--last->count];
        _sys_unlock(&lock);
        if (entry.plain != 0) (*entry.plain)();
        else if (entry.with_result != 0) (*entry.with_result)();
        else return;
    }
}

void __cdecl _cexit(void) {
    call_them();
    _lib_end_first();
    _lib_end_last();
}

void __cdecl _c_exit(void) { _lib_end_last(); }

void __cdecl exit(int code) {
    _cexit();
    _sys_exit(code);
}

void __cdecl _exit(int code) {
    _c_exit();
    _sys_exit(code);
}
