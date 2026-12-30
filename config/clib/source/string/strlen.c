/* strlen: the length of a text */
#include <string.h>

#ifdef _MSC_VER
#pragma function(strlen)
#endif

size_t __cdecl strlen(const char *text) {
    const char *end = text;
    while (*end != 0) ++end;
    return (size_t)(end - text);
}
