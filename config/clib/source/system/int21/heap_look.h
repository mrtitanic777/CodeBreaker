/* heap_look.h -- _heapwalk and _heapset for one of the heaps of 16 bits; a source says which. */
#include <malloc.h>
#include "blocks.h"

int __cdecl WALK(_HEAPINFO *at) {
    unsigned __far *block;
    const int state = CHECK();
    if (state != _HEAPOK) return state;
    block = (unsigned __far *)NEXT((void __far *)at->_pentry);
    if (block == 0) return _HEAPEND;
    at->_pentry = (int __far *)block;
    at->_size = _heap_size(block);
    at->_useflag = _heap_is_used(block) ? _USEDENTRY : _FREEENTRY;
    return _HEAPOK;
}

int __cdecl SET(unsigned int value) {
    const int state = CHECK();
    if (state == _HEAPOK) FILL((char)value);
    return state;
}
