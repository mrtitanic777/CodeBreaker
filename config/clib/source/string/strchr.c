/* strchr: a character looked for in a text */
#include <string.h>

char *__cdecl strchr(const char *in, int c) {
    for (; *in != (char)c; ++in)
        if (*in == 0) return 0;
    return (char *)in;
}
