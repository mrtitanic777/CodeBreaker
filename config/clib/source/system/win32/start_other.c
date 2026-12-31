/* _sys_start _sys_program_type _sys_is_searched _cwait: another program */
#include <errno.h>
#include <process.h>
#include <string.h>
#include "win32.h"
#include "child.h"

const char *__cdecl _sys_program_type(int i) {
    static const char *const types[] = {".com", ".exe", ".bat", ".cmd", 0};
    return types[i];
}

/* (a folder's name before it, with \, does not matter) */
int __cdecl _sys_is_searched(const char *name) { return strpbrk(name, "/:") == 0; }

/* All the texts one behind the other in a block, each with `end` behind it, and a 0 behind the last. Null: there is no memory. */
static char *joined(const char *const *texts, char end) {
    const char *const *text;
    size_t size = 2;
    char *all, *to;
    for (text = texts; *text != 0; ++text) size += strlen(*text) + 1;
    all = to = _sys_allocate(size, 1);
    if (all == 0) return 0;
    for (text = texts; *text != 0; ++text) {
        const size_t length = strlen(*text);
        memcpy(to, *text, length);
        to[length] = end;
        to += length + 1;
    }
    if (end != 0 && to != all) to[-1] = 0;
    return all;
}

int __cdecl _sys_start(const char *path, const char *const *words, const char *const *variables, int how, int *result) {
    PROCESS_INFORMATION made;
    char *line, *environment = 0;
    int error;
    if (how < SYS_WAITS || how > SYS_DETACHED) return 87;
    line = joined(words, ' ');
    if (variables != 0) environment = joined(variables, 0);
    if (line == 0 || (variables != 0 && environment == 0)) error = 8;
    else error = _win32_child(path, line, environment, how == SYS_DETACHED ? 8 : 0, &made);     /* DETACHED_PROCESS */
    if (line != 0) _sys_release(line);
    if (environment != 0) _sys_release(environment);
    if (error != 0) return error;
    if (how == SYS_REPLACED) _exit(0);
    if (how == SYS_GOES_ON || how == SYS_GOES_ON_TOO) {
        *result = (int)made.hProcess;
        return 0;
    }
    if (how == SYS_WAITS) error = _win32_wait(made.hProcess, result);
    CloseHandle(made.hProcess);
    return error;
}

int __cdecl _cwait(int *code, int program, int action) {
    int result, error;
    (void)action;
    error = program == 0 || program == -1 ? 128 : _win32_wait((HANDLE)program, &result);
    if (error != 0) {
        _lib_failed(error == 6 ? 128 : error);              /* ERROR_WAIT_NO_CHILDREN: ECHILD */
        return -1;
    }
    CloseHandle((HANDLE)program);
    if (code != 0) *code = result;
    return program;
}
