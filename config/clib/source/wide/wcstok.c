/* wcstok: the words of a text, one with each call */
#include <wchar.h>
#include "../library.h"

/* Whether `c` is one of the characters of `any`. */
static int is_among(wchar_t c, const wchar_t *any) {
    for (; *any != 0; ++any)
        if (*any == c) return 1;
    return 0;
}

wchar_t *__cdecl wcstok(wchar_t *in, const wchar_t *between) {
    wchar_t **const next = &_sys_thread()->next_wide_word;
    wchar_t *word = in != 0 ? in : *next;
    if (word == 0) return 0;
    while (*word != 0 && is_among(*word, between)) ++word;
    in = word;
    while (*in != 0 && !is_among(*in, between)) ++in;
    *next = *in != 0 ? in + 1 : in;
    if (in == word) return 0;
    *in = 0;
    return word;
}
