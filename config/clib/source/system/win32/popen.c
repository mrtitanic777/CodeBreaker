/* _lib_open_command _popen _pclose: a command that runs beside the program, with a stream to it or from it */
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../files/open_files.h"
#include "command.h"
#include "win32.h"

API HANDLE SYSTEM GetCurrentProcess(void);
API BOOL SYSTEM DuplicateHandle(HANDLE from, HANDLE handle, HANDLE to, HANDLE *second, DWORD access, BOOL inherit, DWORD options);

struct command {
    struct command *next;
    FILE *stream;
    int program;
};
static struct command *first;
static long lock;

/* The file once more, by a number that no child gets. */
static int kept(int file) {
    const HANDLE me = GetCurrentProcess();
    HANDLE second;
    if (!(_lib_files[file].flags & IS_OPEN) || !DuplicateHandle(me, (HANDLE)_lib_files[file].handle, me, &second, 0, 0, 2)) return -1;     /* DUPLICATE_SAME_ACCESS */
    return _lib_new_file((long)second, _lib_files[file].flags | IS_KEPT);
}

FILE *__cdecl _lib_open_command(const void *text, const char *mode, int (__cdecl *starts)(const void *text)) {
    const int is_read = *mode == 'r', theirs = is_read ? 1 : 0;     /* (the command writes to its file 1, or reads its file 0) */
    struct command *command;
    int ends[2], before, how = _O_NOINHERIT;
    if (*mode != 'r' && *mode != 'w') {
        errno = EINVAL;
        return 0;
    }
    if (strchr(mode, 'b') != 0) how |= _O_BINARY;
    else if (strchr(mode, 't') != 0) how |= _O_TEXT;
    command = _sys_allocate(sizeof(struct command), 1);
    if (command == 0) {
        errno = ENOMEM;
        return 0;
    }
    if (_pipe(ends, 1024, how) != 0) {
        _sys_release(command);
        return 0;
    }
    /* The program that starts has the files 0, 1 and 2 of this one: for that moment one of them is the pipe. (It gets no other end of it: the end of a
       pipe is only seen when nobody can write to it any more.) */
    _sys_lock(&lock);
    if (theirs == 1) fflush(stdout);
    before = kept(theirs);
    command->program = -1;
    if (_dup2(ends[theirs], theirs) == 0) command->program = starts(text);
    if (before != -1) {
        _dup2(before, theirs);
        _close(before);
    } else {
        _close(theirs);
    }
    _close(ends[theirs]);
    if (command->program != -1) command->stream = _fdopen(ends[1 - theirs], mode);
    if (command->stream != 0) {
        command->next = first;
        first = command;
    }
    _sys_unlock(&lock);
    if (command->stream != 0) return command->stream;
    _close(ends[1 - theirs]);
    _sys_release(command);
    return 0;
}

static int __cdecl starts(const void *text) {
    const char *shell = getenv("COMSPEC");
    if (shell == 0) shell = "cmd.exe";
    return _spawnlp(_P_NOWAIT, shell, shell, "/c", (const char *)text, (char *)0);
}

FILE *__cdecl _popen(const char *text, const char *mode) { return _lib_open_command(text, mode, starts); }

/* It waits for the command to end, and gives its exit code. */
int __cdecl _pclose(FILE *stream) {
    struct command **place, *command;
    int code = -1;
    _sys_lock(&lock);
    for (place = &first; (command = *place) != 0 && command->stream != stream; place = &command->next) {}
    if (command != 0) *place = command->next;
    _sys_unlock(&lock);
    if (stream == 0 || command == 0) return -1;
    fclose(stream);
    if (_cwait(&code, command->program, _WAIT_GRANDCHILD) == -1) code = -1;
    _sys_release(command);
    return code;
}
