/* gets: a line of the input, without its end */
#include <stdio.h>
#include "streams.h"

char *__cdecl gets(char *to) {
    char *at = to;
    int c;
    _lib_hold(stdin);
    while ((c = _lib_get(stdin)) != EOF && c != '\n') *at++ = (char)c;
    _lib_let_go(stdin);
    if (c == EOF && at == to) return 0;
    *at = 0;
    return to;
}
