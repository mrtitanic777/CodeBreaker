/* wcspbrk: the first of any of these characters in a text */
#include <wchar.h>

wchar_t *__cdecl wcspbrk(const wchar_t *in, const wchar_t *any) {
    for (; *in != 0; ++in) {
        const wchar_t *a = any;
        for (; *a != 0; ++a)
            if (*a == *in) return (wchar_t *)in;
    }
    return 0;
}
