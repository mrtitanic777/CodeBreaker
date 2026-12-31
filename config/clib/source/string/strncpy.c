/* strncpy: a text copied, but no more than so much */
#include <string.h>

/* The rest is filled with 0; a longer text has none at its end. */
char *__cdecl strncpy(char *to, const char *from, size_t count) {
    char *t = to;
    for (; count > 0 && *from != 0; --count) *t++ = *from++;
    for (; count > 0; --count) *t++ = 0;
    return to;
}
