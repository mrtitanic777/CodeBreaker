/* strcat: a text put behind another */
#include <string.h>

#ifdef _MSC_VER
#pragma function(strcat)
#endif

char *__cdecl strcat(char *to, const char *from) {
    char *t = to;
    while (*t != 0) ++t;
    while ((*t++ = *from++) != 0) {}
    return to;
}
