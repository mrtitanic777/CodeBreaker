/* _lib_double_field_by: a double as printf writes it, character by character to somebody else */
#include "../format/format.h"

struct taker {
    void (__cdecl *take)(void *to, char c);
    void *to;
};

/* (`stream` is a taker) */
static size_t __cdecl pass_on(const char *from, size_t count, FILE *stream) {
    const struct taker *const taker = (const struct taker *)stream;
    size_t i;
    for (i = 0; i < count; ++i) (*taker->take)(taker->to, from[i]);
    return count;
}

void __cdecl _lib_double_field_by(void (__cdecl *take)(void *to, char c), void *to, const struct conversion *c, va_list *more) {
    ADDRESSED struct taker taker;
    ADDRESSED struct sink sink;
    if (_lib_format_double == 0) _amsg_exit(2);
    taker.take = take;
    taker.to = to;
    sink.write = pass_on;
    sink.stream = (FILE *)&taker;
    sink.at = sink.piece;
    sink.room = sizeof(sink.piece);
    sink.count = sink.failed = 0;
    (*_lib_format_double)(&sink, c, more);
    pass_on(sink.piece, sink.at - sink.piece, sink.stream);
}
