/* wcstombs: a text of wide characters made one of plain ones */
#include <errno.h>
#include <stddef.h>
#include <stdlib.h>

/* Without a place for the result it is only counted: in 32 bits all of it. */
#ifdef _LIB_16
#define IS_UNLIMITED(to) 0
#else
#define IS_UNLIMITED(to) ((to) == 0)
#endif

size_t __cdecl wcstombs(char *to, const wchar_t *text, size_t count) {
    size_t n = 0;
    for (; (IS_UNLIMITED(to) || n < count) && text[n] != 0; ++n) {
        if (text[n] > 255) {
#ifdef EILSEQ
            errno = EILSEQ;
#endif
            return (size_t)-1;
        }
        if (to != 0) to[n] = (char)text[n];
    }
    if (to != 0 && n < count) to[n] = 0;
    return n;
}
