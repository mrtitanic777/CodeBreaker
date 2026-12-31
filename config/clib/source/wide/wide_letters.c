/* _wcsicmp _wcsnicmp _wcslwr _wcsupr _wcsncoll _wcsicoll _wcsnicoll: small and large letters, and the order of the locale */
#include <wchar.h>

int __cdecl _wcsnicmp(const wchar_t *a, const wchar_t *b, size_t count) {
    for (; count > 0; --count, ++a, ++b) {
        const wchar_t x = towlower(*a), y = towlower(*b);
        if (x != y) return (int)x - (int)y;
        if (x == 0) break;
    }
    return 0;
}

int __cdecl _wcsicmp(const wchar_t *a, const wchar_t *b) {
    for (;; ++a, ++b) {
        const wchar_t x = towlower(*a), y = towlower(*b);
        if (x != y) return (int)x - (int)y;
        if (x == 0) return 0;
    }
}

wchar_t *__cdecl _wcslwr(wchar_t *text) {
    wchar_t *t = text;
    for (; *t != 0; ++t) *t = towlower(*t);
    return text;
}

wchar_t *__cdecl _wcsupr(wchar_t *text) {
    wchar_t *t = text;
    for (; *t != 0; ++t) *t = towupper(*t);
    return text;
}

/* (the country is always "C") */
int __cdecl _wcsncoll(const wchar_t *a, const wchar_t *b, size_t count) { return wcsncmp(a, b, count); }
int __cdecl _wcsicoll(const wchar_t *a, const wchar_t *b) { return _wcsicmp(a, b); }
int __cdecl _wcsnicoll(const wchar_t *a, const wchar_t *b, size_t count) { return _wcsnicmp(a, b, count); }
