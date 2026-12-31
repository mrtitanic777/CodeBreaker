/* localeconv: how numbers and money are written */
#include <limits.h>
#include <locale.h>

extern char _lib_unset;                 /* CHAR_MAX as the program sees it, if that is another one */

struct lconv *__cdecl localeconv(void) {
    static struct lconv c = {".", "", "", "", "", "", "", "", "", "", CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX};
    if (_lib_unset != 0)
        c.int_frac_digits = c.frac_digits = c.p_cs_precedes = c.p_sep_by_space = c.n_cs_precedes = c.n_sep_by_space = c.p_sign_posn = c.n_sign_posn = _lib_unset;
    return &c;
}
