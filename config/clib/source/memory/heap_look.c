/* _heapwalk _heapset _heapadd: the blocks of the heap, one after the other */
#include <errno.h>
#include <malloc.h>
#include "../library.h"

/* `at->_pentry` null: the first one. */
int __cdecl _heapwalk(_HEAPINFO *at) {
    ADDRESSED struct sys_block next;
    const int state = _heapchk();
    if (state != _HEAPOK) return state;
    if (!_sys_next_block(at->_pentry, &next)) return _HEAPEND;
    at->_pentry = next.at;
    at->_size = next.size;
    at->_useflag = next.is_used ? _USEDENTRY : _FREEENTRY;
    return _HEAPOK;
}

/* What is not in use is filled with `value`. */
int __cdecl _heapset(unsigned int value) {
    const int state = _heapchk();
    if (state == _HEAPOK) _sys_fill_heap((char)value);
    return state;
}

/* (the heap takes its memory from the system alone) */
int __cdecl _heapadd(void _LIB_FAR *memory, size_t size) {
    (void)memory;
    (void)size;
    errno = ENOMEM;
    return -1;
}
