/* strchr strrchr strstr strpbrk strspn strcspn: something found in a text */
#include <string.h>

char *__cdecl strchr(const char *in, int c) {
    for (; *in != (char)c; ++in)
        if (*in == 0) return 0;
    return (char *)in;
}

char *__cdecl strrchr(const char *in, int c) {
    const char *found = 0;
    for (;; ++in) {
        if (*in == (char)c) found = in;
        if (*in == 0) return (char *)found;
    }
}

char *__cdecl strstr(const char *in, const char *text) {
    for (;; ++in) {
        size_t i = 0;
        while (text[i] != 0 && in[i] == text[i]) ++i;
        if (text[i] == 0) return (char *)in;
        if (in[i] == 0) return 0;       /* (what is left is shorter than the text) */
    }
}

/* How many characters from the first on are among `any`, or are not. */
static size_t run(const char *in, const char *any, int among) {
    size_t n = 0;
    for (; in[n] != 0; ++n)
        if ((strchr(any, in[n]) != 0) != among) break;
    return n;
}

size_t __cdecl strspn(const char *in, const char *any) { return run(in, any, 1); }
size_t __cdecl strcspn(const char *in, const char *any) { return run(in, any, 0); }

char *__cdecl strpbrk(const char *in, const char *any) {
    in += run(in, any, 0);
    return *in == 0 ? 0 : (char *)in;
}
