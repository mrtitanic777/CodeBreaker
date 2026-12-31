/* _sys_run _sys_set_variable: other programs, and what they find in their environment */
#include <string.h>
#include "child.h"

#define ROOM 261

API DWORD SYSTEM SYSTEMS(GetEnvironmentVariable)(const character *name, character *to, DWORD size);
API BOOL SYSTEM SYSTEMS(SetEnvironmentVariable)(const character *name, const character *value);
API DWORD SYSTEM SYSTEMS(GetFileAttributes)(const character *path);

/* COMSPEC, or the interpreter that is found by its name: CMD.EXE, on Windows 95 COMMAND.COM. */
int __cdecl SYS(run)(const character *command, int *code) {
    static const character *const names[] = {TEXT("cmd.exe"), TEXT("command.com")};
    character shell[ROOM];
    PROCESS_INFORMATION made;
    int i, error = 2;
    DWORD length = SYSTEMS(GetEnvironmentVariable)(TEXT("COMSPEC"), shell, ROOM);
    if (length == 0 || length >= ROOM) shell[0] = 0;
    if (command == 0) return shell[0] != 0 && SYSTEMS(GetFileAttributes)(shell) != 0xffffffffUL ? 0 : 2;
    for (i = shell[0] != 0 ? -1 : 0; i < 2; ++i) {
        const character *program = i < 0 ? shell : names[i];
        character *line = _sys_allocate((STR(len)(program) + STR(len)(command) + 8) * sizeof(character), 0);
        if (line == 0) return 8;
        STR(cpy)(line, TEXT("\""));
        STR(cat)(line, program);
        STR(cat)(line, TEXT("\" /c "));
        STR(cat)(line, command);
        error = NAMED(_win32_child, _win32_wide_child)(0, line, 0, 0, &made);
        _sys_release(line);
        if (error != 0) continue;
        error = _win32_wait(made.hProcess, code);
        CloseHandle(made.hProcess);
        return error;
    }
    return error;
}

int __cdecl SYS(set_variable)(const character *name, size_t length, const character *value) {
    character *copy = _sys_allocate((length + 1) * sizeof(character), 0);
    int error;
    if (copy == 0) return 8;
    memcpy(copy, name, length * sizeof(character));
    copy[length] = 0;
    error = SYSTEMS(SetEnvironmentVariable)(copy, *value == 0 ? 0 : value) || *value == 0 ? 0 : _win32_error();
    _sys_release(copy);
    return error;
}
