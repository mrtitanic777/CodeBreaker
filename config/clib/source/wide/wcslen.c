/* wcslen: how long a text is */
#include <wchar.h>

size_t __cdecl wcslen(const wchar_t *text) {
    const wchar_t *end = text;
    while (*end != 0) ++end;
    return end - text;
}
