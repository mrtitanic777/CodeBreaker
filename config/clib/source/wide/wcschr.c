/* wcschr: the first place of a character in a text */
#include <wchar.h>

wchar_t *__cdecl wcschr(const wchar_t *in, wchar_t c) {
    for (; *in != c; ++in)
        if (*in == 0) return 0;
    return (wchar_t *)in;
}
