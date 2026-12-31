/* command.h -- what _popen and _wpopen share. */
#ifndef COMMAND_H
#define COMMAND_H

#include <stdio.h>

/* A stream to or from a command. `mode`: r or w, and t or b behind it. `starts` starts the command `text` and gives its handle, or -1. Null: it does not run. */
FILE *__cdecl _lib_open_command(const void *text, const char *mode, int (__cdecl *starts)(const void *text));

#endif
