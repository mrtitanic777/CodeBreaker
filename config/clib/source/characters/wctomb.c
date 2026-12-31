/* wctomb: a wide character made a plain one */
#include <errno.h>
#include <stddef.h>
#include <stdlib.h>

int __cdecl wctomb(char *to, wchar_t c) {
    if (to == 0) return 0;
    if (c > 255) {
#ifdef EILSEQ
        errno = EILSEQ;
#endif
        return -1;
    }
    *to = (char)c;
    return 1;
}
