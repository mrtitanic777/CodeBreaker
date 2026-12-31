/* _sys_run: another program, by COMMAND.COM */
#include <stdlib.h>
#include <string.h>
#include "../int21/blocks.h"

/* What DOS is told of a program to start. */
struct start {
    unsigned environment;               /* its segment; 0: a copy of ours */
    const char __far *line;             /* the length, the words, CR */
    const char __far *names[2];         /* two file names of old programs */
};

/* The variables as they are now, in a segment of their own. 0: there is no room. */
static unsigned environment(void) {
    char __far *to;
    char **variable;
    size_t size = 1;
    unsigned segment;
    for (variable = _environ; *variable != 0; ++variable) size += strlen(*variable) + 1;
    segment = _heap_segment(size);
    if (segment == 0) return 0;
    to = FAR_POINTER(segment, 0);
    for (variable = _environ; *variable != 0; ++variable) {
        const char *from = *variable;
        do *to++ = *from; while (*from++ != 0);
    }
    *to = 0;
    return segment;
}

/* (getenv is the program's to replace) */
static const char *shell(void) {
    char **variable;
    for (variable = _environ; *variable != 0; ++variable)
        if (memcmp(*variable, "COMSPEC=", 8) == 0) return *variable + 8;
    return "\\COMMAND.COM";
}

int __cdecl _sys_run(const char *command, int *code) {
    static const char no_name[37] = {0};
    const char *program = shell();
    struct registers r = {0};
    struct start start;
    char line[130];
    unsigned attributes, result;
    size_t length;
    int error;
    if (command == 0) return _sys_attributes(program, &attributes);
    if (_osmajor < 3) return 1;                         /* (DOS 2 does not keep the stack) */
    length = strlen(command) + 4;
    if (length > 126) return 10;
    line[0] = (char)length;
    strcpy(line + 1, " /C ");
    strcat(line, command);
    line[length + 1] = '\r';
    start.environment = environment();
    start.line = line;
    start.names[0] = start.names[1] = no_name;
    r.ax = 0x4b00;
    r.ds = SEGMENT_OF(program);
    r.dx = OFFSET_OF(program);
    r.es = SEGMENT_OF(&start);
    r.bx = OFFSET_OF(&start);
    error = _int21(&r);
    if (start.environment != 0) _heap_release_segment(start.environment);
    if (error != 0) return error;
    _int21_short(0x4d00, 0, 0, 0, &result);
    *code = (int)(result & 0xff);
    return 0;
}
