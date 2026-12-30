/* strcpy: a text copied */
#include <string.h>

#ifdef _MSC_VER
#pragma function(strcpy)
#endif

char *__cdecl strcpy(char *to, const char *from) {
    char *t = to;
    while ((*t++ = *from++) != 0) {}
    return to;
}
