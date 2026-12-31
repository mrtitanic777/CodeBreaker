/* locale.h. Only "C" is asked for by name: Microsoft's 2.0 knows the countries of Windows, too. */
#include <locale.h>
#include <stdio.h>

int main(void) {
    static const char *const names[] = {0, "C", "POSIX", "xx"};
    const struct lconv *how;
    int i, category;
    for (i = 0; i < 4; ++i)
        for (category = 0; category < 7; ++category) {
            const char *is = setlocale(category, names[i]);
            printf("setlocale %d %s: %s\n", category, names[i] ? names[i] : "null", is ? is : "null");
        }
    how = localeconv();
    printf("[%s][%s][%s][%s][%s][%s][%s][%s][%s][%s]", how->decimal_point, how->thousands_sep, how->grouping, how->int_curr_symbol, how->currency_symbol, how->mon_decimal_point,
           how->mon_thousands_sep, how->mon_grouping, how->positive_sign, how->negative_sign);
    printf(" %d %d %d %d %d %d %d %d\n", how->int_frac_digits, how->frac_digits, how->p_cs_precedes, how->p_sep_by_space, how->n_cs_precedes, how->n_sep_by_space, how->p_sign_posn,
           how->n_sign_posn);
    return 0;
}
