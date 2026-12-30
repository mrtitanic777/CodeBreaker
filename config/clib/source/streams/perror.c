/* perror: the last error in words, to the error output */
#include <errno.h>
#include <io.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "streams.h"

static void say(const char *text) {
    unsigned length = 0;
    while (text[length] != 0) ++length;
    _write(2, text, length);
}

void __cdecl perror(const char *before) {
    const int error = errno;
    if (before != 0 && *before != 0) {
        say(before);
        say(": ");
    }
    say(_sys_errlist[error < 0 || error >= _sys_nerr ? 15 : error]);                /* (15: unknown) */
    say("\n");
}
