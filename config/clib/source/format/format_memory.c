/* _lib_format_memory: a text with values in it, to memory */
#include "format.h"

/* The 0 at the end is written if there is room. */
int __cdecl _lib_format_memory(character *to, size_t size, const character *format, va_list more) {
    ADDRESSED struct sink sink;
    int count;
    sink.write = 0;
    sink.at = to;
    sink.room = size;
    sink.count = sink.failed = 0;
    count = _lib_format(&sink, format, more);
    if (sink.room != 0) *sink.at = 0;
    return count;
}
