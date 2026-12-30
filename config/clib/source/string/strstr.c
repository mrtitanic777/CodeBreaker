/* strstr: a text looked for in a text */
#include <string.h>

char *__cdecl strstr(const char *in, const char *text) {
    for (;; ++in) {
        size_t i = 0;
        while (text[i] != 0 && in[i] == text[i]) ++i;
        if (text[i] == 0) return (char *)in;
        if (in[i] == 0) return 0;       /* (what is left is shorter than the text) */
    }
}
