/* strtok: the words of a text, one with each call */
#include <string.h>
#include "../library.h"

/* Whether `c` is one of the characters of `any`. */
static int is_among(char c, const char *any) {
    for (; *any != 0; ++any)
        if (*any == c) return 1;
    return 0;
}

char *__cdecl strtok(char *in, const char *between) {
    struct thread *mine = _sys_thread();
    char *word = in != 0 ? in : mine->next_word;
    if (word == 0) return 0;
    while (*word != 0 && is_among(*word, between)) ++word;
    in = word;
    while (*in != 0 && !is_among(*in, between)) ++in;
    mine->next_word = *in != 0 ? in + 1 : in;
    if (in == word) return 0;
    *in = 0;
    return word;
}
