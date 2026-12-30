/* fwrite: members of an array written */
#include <stdio.h>
#include "streams.h"

/* How many are whole. */
size_t __cdecl fwrite(const void *from, size_t size, size_t count, FILE *stream) {
    size_t written;
    if (size == 0 || count == 0) return 0;
    _lib_hold(stream);
    written = _lib_write(from, size * count, stream);
    _lib_let_go(stream);
    return written / size;
}
