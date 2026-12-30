/* getchar: the next character of the input */
#include <stdio.h>
#include "streams.h"

int __cdecl getchar(void) {
    int result;
    _lib_hold(stdin);
    result = _lib_get(stdin);
    _lib_let_go(stdin);
    return result;
}
