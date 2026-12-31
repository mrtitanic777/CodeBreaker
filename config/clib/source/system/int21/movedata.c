/* _movedata: bytes from one place to another, each by its segment and its place there */
#include <memory.h>
#include "int21.h"

void __cdecl _movedata(unsigned int from_segment, unsigned int from, unsigned int to_segment, unsigned int to, unsigned int count) {
    const char __far *source = FAR_POINTER(from_segment, from);
    char __far *target = FAR_POINTER(to_segment, to);
    while (count-- > 0) *target++ = *source++;
}
