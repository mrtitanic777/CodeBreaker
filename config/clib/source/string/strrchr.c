/* strrchr: a character looked for in a text from its end */
#include <string.h>

char *__cdecl strrchr(const char *in, int c) {
    const char *found = 0;
    for (;; ++in) {
        if (*in == (char)c) found = in;
        if (*in == 0) return (char *)found;
    }
}
