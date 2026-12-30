/* strtok: the words of a text, one with each call */
#include <string.h>
#include "library.h"

char *__cdecl strtok(char *in, const char *between) {
    struct thread *mine = _sys_thread();
    char *word = in != 0 ? in : mine->next_word;
    if (word == 0) return 0;
    word += strspn(word, between);
    if (*word == 0) {
        mine->next_word = word;
        return 0;
    }
    in = word + strcspn(word, between);
    if (*in != 0) *in++ = 0;
    mine->next_word = in;
    return word;
}
