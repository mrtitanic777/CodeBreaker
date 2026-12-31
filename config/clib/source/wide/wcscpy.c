/* wcscpy: a text copied */
#include <wchar.h>

wchar_t *__cdecl wcscpy(wchar_t *to, const wchar_t *from) {
    wchar_t *t = to;
    while ((*t++ = *from++) != 0) {}
    return to;
}
