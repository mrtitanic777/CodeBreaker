/* _sys_run: a command, by COMMAND.COM */
#include <stdlib.h>
#include <string.h>
#include "../int21/int21.h"
#include "child.h"

/* (getenv is the program's to replace) */
static const char *shell(void) {
    char **variable;
    for (variable = _environ; *variable != 0; ++variable)
        if (memcmp(*variable, "COMSPEC=", 8) == 0) return *variable + 8;
    return "\\COMMAND.COM";
}

int __cdecl _sys_run(const char *command, int *code) {
    const char *program = shell();
    char line[MOST_IN_A_LINE + 1];
    unsigned attributes;
    if (command == 0) return _sys_attributes(program, &attributes);
    if (strlen(command) + 4 > MOST_IN_A_LINE) return 10;
    strcpy(line, " /c ");
    strcat(line, command);
    return _dos_child(program, line, 0, code);
}
