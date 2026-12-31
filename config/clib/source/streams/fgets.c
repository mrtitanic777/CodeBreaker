/* fgets: a line, its end with it */
#include <stdio.h>
#include "streams.h"

char *__cdecl fgets(char *to, int size, FILE *stream) {
    char *at = to;
    int c = 0;
    if (size <= 0) return 0;
    _lib_hold(stream);
    while (--size > 0 && c != '\n') {
        c = _lib_get(stream);
        if (c == EOF) break;
        *at++ = (char)c;
    }
    _lib_let_go(stream);
    if (c == EOF && at == to) return 0;
    *at = 0;
    return to;
}
