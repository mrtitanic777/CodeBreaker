/* _lib_arguments __argc __argv _pgmptr: the command line as main has it */
#include <stdlib.h>
#include "../character.h"
#include "../library.h"

character _LIB_FAR *_LIB_NEAR NAMED(_pgmptr, _wpgmptr) = 0;
character **NAMED(__argv, __wargv) = 0;
#ifndef WIDE_TEXT
int __argc = 0;
#endif

static int is_blank(character c) { return c == ' ' || c == '\t'; }

static void put(character *text, size_t *used, character c) {
    if (text != 0) text[*used] = c;
    ++*used;
}

/* The words of `line`, from words[1] on. With `words` and `text` they are written there; how much room both need is counted in
   any case.

   A blank ends a word, but not between quotes. 2n backslashes before a quote are n, and the quote begins or ends; 2n+1 are
   n and a quote that is a character. Two quotes where quotes are open are one character and close them. */
static void split(const character *line, character **words, character *text, int *count, size_t *room) {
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

void __cdecl LIB(arguments)(void) {
    const size_t name = SYS(program)(0, 0), length = SYS(command_line)(0, 0);
    character *line = _sys_allocate(length * sizeof(character), 0), *place, **words;
    char *block;
    ADDRESSED size_t room;
    ADDRESSED int count;
    size_t pointers;
    if (line == 0) _amsg_exit(8);
    SYS(command_line)(line, length);
    split(line, 0, 0, &count, &room);
    pointers = (count + 1) * sizeof(character *);
    block = _sys_allocate(pointers + (name + room) * sizeof(character), 0);
    if (block == 0) _amsg_exit(8);
    words = (character **)block;
    place = (character *)(block + pointers);
    SYS(program)(place, name);
    words[0] = place;
    NAMED(_pgmptr, _wpgmptr) = place;
    NAMED(__argv, __wargv) = words;
    split(line, words, place + name, &__argc, &room);
    _sys_release(line);
}
