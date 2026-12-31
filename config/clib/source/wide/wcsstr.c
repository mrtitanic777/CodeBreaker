/* wcsstr: a text looked for in a text */
#include <wchar.h>

wchar_t *__cdecl wcsstr(const wchar_t *in, const wchar_t *text) {
    for (;; ++in) {
        size_t i = 0;
        while (text[i] != 0 && in[i] == text[i]) ++i;
        if (text[i] == 0) return (wchar_t *)in;
        if (in[i] == 0) return 0;       /* (what is left is shorter than the text) */
    }
}
