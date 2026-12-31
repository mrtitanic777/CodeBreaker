/* wcscspn: how long a text has none of these characters */
#include <wchar.h>

size_t __cdecl wcscspn(const wchar_t *in, const wchar_t *any) {
    size_t n = 0;
    for (; in[n] != 0; ++n) {
        const wchar_t *a = any;
        while (*a != 0 && *a != in[n]) ++a;
        if (*a != 0) break;
    }
    return n;
}
