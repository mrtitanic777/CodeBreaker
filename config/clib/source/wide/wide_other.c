/* _wcsdup _wcsrev _wcsset _wcsnset: a text copied to the heap, turned round, filled */
#include <stdlib.h>
#include <wchar.h>

wchar_t *__cdecl _wcsdup(const wchar_t *text) {
    wchar_t *copy;
    if (text == 0) return 0;
    copy = malloc((wcslen(text) + 1) * sizeof *copy);
    return copy == 0 ? 0 : wcscpy(copy, text);
}

wchar_t *__cdecl _wcsrev(wchar_t *text) {
    size_t i = 0, j = wcslen(text);
    for (; i + 1 < j; ++i) {
        const wchar_t c = text[--j];
        text[j] = text[i];
        text[i] = c;
    }
    return text;
}

wchar_t *__cdecl _wcsset(wchar_t *text, wchar_t c) {
    wchar_t *t = text;
    for (; *t != 0; ++t) *t = c;
    return text;
}

wchar_t *__cdecl _wcsnset(wchar_t *text, wchar_t c, size_t count) {
    wchar_t *t = text;
    for (; count > 0 && *t != 0; --count, ++t) *t = c;
    return text;
}
