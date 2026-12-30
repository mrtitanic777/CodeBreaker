/* strcspn: how many characters from the first on are not among some */
#include <string.h>

/* Whether `c` is one of the characters of `any`. */
static int is_among(char c, const char *any) {
    for (; *any != 0; ++any)
        if (*any == c) return 1;
    return 0;
}

size_t __cdecl strcspn(const char *in, const char *any) {
    size_t n = 0;
    while (in[n] != 0 && !is_among(in[n], any)) ++n;
    return n;
}
