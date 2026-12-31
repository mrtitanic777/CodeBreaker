/* wcsncmp: the beginnings of two texts compared */
#include <wchar.h>

int __cdecl wcsncmp(const wchar_t *a, const wchar_t *b, size_t count) {
    for (; count > 0; --count, ++a, ++b) {
        if (*a != *b) return (int)*a - (int)*b;
        if (*a == 0) break;
    }
    return 0;
}
