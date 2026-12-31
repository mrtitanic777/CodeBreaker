/* wcscat: a text put behind another */
#include <wchar.h>

wchar_t *__cdecl wcscat(wchar_t *to, const wchar_t *from) {
    wchar_t *t = to;
    while (*t != 0) ++t;
    while ((*t++ = *from++) != 0) {}
    return to;
}
