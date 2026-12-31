/* localeconv: how numbers and money are written */
#include <limits.h>
#include <locale.h>

struct lconv *__cdecl localeconv(void) {
    static struct lconv c = {".", "", "", "", "", "", "", "", "", "", CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX};
    return &c;
}
