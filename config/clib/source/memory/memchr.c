/* memchr: a byte looked for in a block */
#include <string.h>

void *__cdecl memchr(const void *in, int byte, size_t count) {
    const unsigned char *p = in;
    for (; count > 0; --count, ++p)
        if (*p == (unsigned char)byte) return (void *)p;
    return 0;
}
