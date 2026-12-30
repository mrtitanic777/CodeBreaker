/* strpbrk: the first character that is among some */
#include <string.h>

/* Whether `c` is one of the characters of `any`. */
static int is_among(char c, const char *any) {
    for (; *any != 0; ++any)
        if (*any == c) return 1;
    return 0;
}

char *__cdecl strpbrk(const char *in, const char *any) {
    for (; *in != 0; ++in)
        if (is_among(*in, any)) return (char *)in;
    return 0;
}
