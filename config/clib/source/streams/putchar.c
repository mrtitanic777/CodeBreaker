/* putchar: a character to the output */
#include <stdio.h>
#include "streams.h"

int __cdecl putchar(int c) {
    int result;
    _lib_hold(stdout);
    result = _lib_put(c, stdout);
    _lib_let_go(stdout);
    return result;
}
