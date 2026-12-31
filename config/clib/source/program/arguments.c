/* _lib_arguments __argc __argv: the command line as main has it */
#include <stdlib.h>
#include "../library.h"

#ifdef _LIB_16
char __far *__near _pgmptr = 0;
#endif
int __argc = 0;
char **__argv = 0;

static int is_blank(char c) { return c == ' ' || c == '\t'; }

static void put(char *text, size_t *used, char c) {
    if (text != 0) text[*used] = c;
    ++*used;
}

/* The words of `line`, from words[1] on. With `words` and `text` they are written there; how much room both need is counted in
   any case.

   A blank ends a word, but not between quotes. 2n backslashes before a quote are n, and the quote begins or ends; 2n+1 are
   n and a quote that is a character. Two quotes where quotes are open are one character and close them. */
static void split(const char *line, char **words, char *text, int *count, size_t *room) {
    int n = 1, open = 0;
    ADDRESSED size_t used;
    used = 0;
    for (;;) {
        while (is_blank(*line)) ++line;
        if (*line == 0) break;
        if (words != 0) words[n] = text + used;
        ++n;
        for (; *line != 0 && (open || !is_blank(*line)); ++line) {
            size_t slashes = 0;
            for (; *line == '\\'; ++line) ++slashes;
            if (*line != '"') {
                if (slashes == 0) {
                    put(text, &used, *line);
                } else {
                    for (; slashes > 0; --slashes) put(text, &used, '\\');
                    --line;             /* what follows them is looked at next */
                }
                continue;
            }
            for (; slashes > 1; slashes -= 2) put(text, &used, '\\');
            if (slashes == 1) {
                put(text, &used, '"');
                continue;
            }
            if (open && line[1] == '"') {
                ++line;
                put(text, &used, '"');
            }
            open = !open;
        }
        put(text, &used, 0);
    }
    if (words != 0) words[n] = 0;
    *count = n;
    *room = used;
}

void __cdecl _lib_arguments(void) {
    const size_t name = _sys_program(0, 0), length = _sys_command_line(0, 0);
    char *line = _sys_allocate(length, 0), *place;
    ADDRESSED size_t room;
    ADDRESSED int count;
    size_t pointers;
    if (line == 0) _amsg_exit(8);
    _sys_command_line(line, length);
    split(line, 0, 0, &count, &room);
    pointers = (count + 1) * sizeof(char *);
    place = _sys_allocate(pointers + name + room, 0);
    if (place == 0) _amsg_exit(8);
    __argv = (char **)place;
    place += pointers;
    _sys_program(place, name);
    __argv[0] = place;
#ifdef _LIB_16
    _pgmptr = place;
#endif
    split(line, __argv, place + name, &__argc, &room);
    _sys_release(line);
}
