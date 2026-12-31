/* _sys_start _sys_program_type _sys_is_searched _cwait: another program */
#include <errno.h>
#include <process.h>
#include <string.h>
#include "win32.h"
#include "child.h"

const character *__cdecl SYS(program_type)(int i) {
    static const character *const types[] = {TEXT(".com"), TEXT(".exe"), TEXT(".bat"), TEXT(".cmd"), 0};
    return types[i];
}

/* (a folder's name before it, with \, does not matter) */
int __cdecl SYS(is_searched)(const character *name) { return STR(pbrk)(name, TEXT("/:")) == 0; }

/* All the texts one behind the other in a block, each with `end` behind it, and a 0 behind the last. Null: there is no memory. */
static character *joined(const character *const *texts, character end) {
    const character *const *text;
    size_t size = 2;
    character *all, *to;
    for (text = texts; *text != 0; ++text) size += STR(len)(*text) + 1;
    all = to = _sys_allocate(size * sizeof(character), 1);
    if (all == 0) return 0;
    for (text = texts; *text != 0; ++text) {
        const size_t length = STR(len)(*text);
        memcpy(to, *text, length * sizeof(character));
        to[length] = end;
        to += length + 1;
    }
    if (end != 0 && to != all) to[-1] = 0;
    return all;
}

int __cdecl SYS(start)(const character *path, const character *const *words, const character *const *variables, int how, int *result) {
    PROCESS_INFORMATION made;
    character *line, *environment = 0;
    int error;
    if (how < SYS_WAITS || how > SYS_DETACHED) return 87;
    line = joined(words, ' ');
    if (variables != 0) environment = joined(variables, 0);
    if (line == 0 || (variables != 0 && environment == 0)) error = 8;
    else error = NAMED(_win32_child, _win32_wide_child)(path, line, environment, how == SYS_DETACHED ? 8 : 0, &made);     /* DETACHED_PROCESS */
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

#ifndef WIDE_TEXT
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
#endif
