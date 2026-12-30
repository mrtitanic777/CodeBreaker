/* strncat: a text, but no more than so much of it, put behind another */
#include <string.h>

char *__cdecl strncat(char *to, const char *from, size_t count) {
    char *t = to;
    while (*t != 0) ++t;
    for (; count > 0 && *from != 0; --count) *t++ = *from++;
    *t = 0;
    return to;
}
