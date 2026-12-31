/* locale.h -- the customs of a country. This library knows those of "C" alone. */
#ifndef _INC_LOCALE
#define _INC_LOCALE

#include <stddef.h>
#define _WIDE_COUNTRY
#include <_wide.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LC_ALL 0
#define LC_COLLATE 1
#define LC_CTYPE 2
#define LC_MONETARY 3
#define LC_NUMERIC 4
#define LC_TIME 5
#define LC_MIN LC_ALL
#define LC_MAX LC_TIME

struct lconv {
    char *decimal_point, *thousands_sep, *grouping;
    char *int_curr_symbol, *currency_symbol, *mon_decimal_point, *mon_thousands_sep, *mon_grouping, *positive_sign, *negative_sign;
    char int_frac_digits, frac_digits, p_cs_precedes, p_sep_by_space, n_cs_precedes, n_sep_by_space, p_sign_posn, n_sign_posn;
};

char *_LIB_CALL setlocale(int category, const char *name);      /* name: "C", or "" for the computer's, which is "C", too */
struct lconv *_LIB_CALL localeconv(void);

#ifdef _CHAR_UNSIGNED
/* With /J the largest char is 255. A program that names this variable gets a localeconv that says so. */
#ifdef _LIB_16
extern unsigned int _LIB_CALL _charmax;
static unsigned int *_lib_largest_char = &_charmax;
#else
extern int _LIB_CALL _charmax;
extern __inline int _LIB_CALL _lib_largest_char(void) { return _charmax; }
#endif
#endif

#ifdef __cplusplus
}
#endif

#endif
