/* _heap_segment _heap_resize_segment _heap_release_segment _heap_huge: DOS's memory */
#include "../int21/blocks.h"

unsigned __cdecl _heap_segment(unsigned size) {
    unsigned segment;
    return _int21_short(0x4800, (size + 15) >> 4, 0, 0, &segment) == 0 ? segment : 0;
}

int __cdecl _heap_resize_segment(unsigned segment, unsigned size) {
    struct registers r = {0};
    r.ax = 0x4a00;
    r.es = segment;
    r.bx = (size + 15) >> 4;
    return _int21(&r) == 0;
}

void __cdecl _heap_release_segment(unsigned segment) {
    struct registers r = {0};
    r.ax = 0x4900;
    r.es = segment;
    _int21(&r);
}

unsigned __cdecl _heap_huge(unsigned long size) {
    const unsigned long parts = (size + 15) >> 4;
    ADDRESSED unsigned segment;
    unsigned i, at;
    if (parts > 0xffff || _int21_short(0x4800, (unsigned)parts, 0, 0, &segment) != 0) return 0;
    for (i = 0; i < (unsigned)parts; ++i) {
        unsigned __far *const part = FAR_POINTER(segment + i, 0);
        for (at = 0; at < 8; ++at) part[at] = 0;
    }
    return segment;
}
