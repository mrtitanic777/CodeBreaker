/* wcsncat: the beginning of a text put behind another */
#include <wchar.h>

wchar_t *__cdecl wcsncat(wchar_t *to, const wchar_t *from, size_t count) {
    wchar_t *t = to;
    while (*t != 0) ++t;
    for (; count > 0 && *from != 0; --count) *t++ = *from++;
    *t = 0;
    return to;
}
