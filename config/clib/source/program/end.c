/* _onexit _cexit _c_exit _exit _lib_at_end _lib_is_over: the end of the program */
#include <stdlib.h>
#include "../library.h"

void __cdecl _lib_end_first(void);
void __cdecl _lib_end_last(void);

/* The functions to call, the last one first; each is of one of the two kinds, and `with_result` has a bit for each that gives one.
   C promises room for 32; more are in blocks from the system. */
#define IN_BLOCK 32
struct block {
    struct block *before;
    int count;
    unsigned long with_result;
    function entries[IN_BLOCK];
};
int _lib_is_over = 0;
static struct block first, *last = &first;
static long lock;

int __cdecl _lib_at_end(function plain, _onexit_t with_result) {
    struct block *into;
    _sys_lock(&lock);
    into = last;
    if (into->count == IN_BLOCK) {
        into = _sys_allocate(sizeof(struct block), 0);
        if (into == 0) {
            _sys_unlock(&lock);
            return 0;
        }
        into->before = last;
        into->count = 0;
        into->with_result = 0;
        last = into;
    }
    if (with_result != 0) into->with_result |= 1UL << into->count;
    else into->with_result &= ~(1UL << into->count);
    into->entries[into->count++] = with_result != 0 ? (function)with_result : plain;
    _sys_unlock(&lock);
    return 1;
}

_onexit_t __cdecl _onexit(_onexit_t f) { return _lib_at_end(0, f) ? f : 0; }

/* Each once: one that is added by another while they run is run, too. */
static void call_them(void) {
    for (;;) {
        function next = 0;
        int gives = 0;
        _sys_lock(&lock);
        while (last->count == 0 && last->before != 0) {
            struct block *empty = last;
            last = last->before;
            _sys_release(empty);
        }
        if (last->count != 0) {
            next = last->entries[--last->count];
            gives = (last->with_result >> last->count & 1) != 0;
        }
        _sys_unlock(&lock);
        if (next == 0) return;
        if (gives) (*(_onexit_t)next)();
        else (*next)();
    }
}

void __cdecl _cexit(void) {
    call_them();
    _lib_end_first();
    _lib_end_last();
}

void __cdecl _c_exit(void) { _lib_end_last(); }

void __cdecl _exit(int code) {
    _c_exit();
    _lib_is_over = 1;
    _sys_exit(code);
}
