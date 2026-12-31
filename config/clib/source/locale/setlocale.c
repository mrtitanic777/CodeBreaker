/* setlocale: the customs of a country */
#include <locale.h>

/* This library knows "C" alone; the computer's own, "", are the same. */
char *__cdecl setlocale(int category, const char *name) {
    if (category < LC_MIN || category > LC_MAX) return 0;
    if (name != 0 && name[0] != 0 && (name[0] != 'C' || name[1] != 0)) return 0;
    return "C";
}
