/* _dos_environment _dos_child: a program that this one starts */
#include <stdlib.h>
#include <string.h>
#include "../int21/blocks.h"
#include "child.h"

/* What DOS is told of a program to start. */
struct start {
    unsigned environment;               /* its segment */
    const char __far *line;             /* the length, the words, CR */
    const char __far *names[2];         /* the first two words, as old programs have the names of files */
};

unsigned __cdecl _dos_environment(const char *const *variables) {
    const char *const *variable;
    char __far *to;
    size_t size = 2;
    unsigned segment;
    if (variables == 0) variables = (const char *const *)_environ;
    for (variable = variables; *variable != 0; ++variable) size += strlen(*variable) + 1;
    segment = _heap_segment(size);
    if (segment == 0) return 0;
    to = FAR_POINTER(segment, 0);
    for (variable = variables; *variable != 0; ++variable) {
        const char *from = *variable;
        do *to++ = *from; while (*from++ != 0);
    }
    to[0] = to[1] = 0;
    return segment;
}

/* DOS makes such a name of the word at `from`, and says where it ends. */
static const char __far *old_name(const char __far *from, char __far *to) {
    struct registers r = {0};
    r.ax = 0x2901;
    r.ds = SEGMENT_OF(from);
    r.si = OFFSET_OF(from);
    r.es = SEGMENT_OF(to);
    r.di = OFFSET_OF(to);
    _int21(&r);
    return FAR_POINTER(r.ds, r.si);
}

int __cdecl _dos_child(const char *path, const char *text, const char *const *variables, int *code) {
    static char names[2][37];
    struct registers r = {0};
    struct start start;
    char line[MOST_IN_A_LINE + 2];
    unsigned result;
    const size_t length = strlen(text);
    int error;
    if (_osmajor < 3) return 1;                         /* (DOS 2 does not keep the stack) */
    if (length > MOST_IN_A_LINE) return 10;
    line[0] = (char)length;
    strcpy(line + 1, text);
    line[length + 1] = '\r';
    old_name(old_name(line + 1, names[0]), names[1]);
    start.environment = _dos_environment(variables);
    if (start.environment == 0) return 8;
    start.line = line;
    start.names[0] = names[0];
    start.names[1] = names[1];
    r.ax = 0x4b00;
    r.ds = SEGMENT_OF(path);
    r.dx = OFFSET_OF(path);
    r.es = SEGMENT_OF(&start);
    r.bx = OFFSET_OF(&start);
    error = _int21(&r);
    _heap_release_segment(start.environment);
    if (error != 0) return error;
    _int21_short(0x4d00, 0, 0, 0, &result);
    *code = (int)(result & 0xff);
    return 0;
}
