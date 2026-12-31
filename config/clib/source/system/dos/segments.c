/* _heap_segment _heap_resize_segment _heap_release_segment: DOS's memory */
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
