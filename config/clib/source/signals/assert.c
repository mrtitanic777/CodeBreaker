/* _assert: something that must be true is not */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

void __cdecl _assert(void *text, void *file, unsigned line) {
    fprintf(stderr, "Assertion failed: %s, file %s, line %u\n", (char *)text, (char *)file, line);
    fflush(stderr);
    abort();
}
