/* _wsetlocale: the customs of a country */
#include <locale.h>
#include <wchar.h>

/* (as setlocale: "C" alone, and "", which is the same) */
wchar_t *__cdecl _wsetlocale(int category, const wchar_t *name) {
    if (category < LC_MIN || category > LC_MAX) return 0;
    if (name != 0 && name[0] != 0 && (name[0] != 'C' || name[1] != 0)) return 0;
    return L"C";
}
