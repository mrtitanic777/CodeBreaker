/* _sys_program _sys_command_line _sys_environment _win32_command_line: what the program was started with */
#include <string.h>
#include "win32.h"

API character *SYSTEM SYSTEMS(GetCommandLine)(void);
API DWORD SYSTEM SYSTEMS(GetModuleFileName)(HANDLE module, character *name, DWORD size);
/* (the narrow one has no A in Windows NT 3.1) */
API character *SYSTEM NAMED(GetEnvironmentStrings, GetEnvironmentStringsW)(void);
API BOOL SYSTEM SYSTEMS(FreeEnvironmentStrings)(character *strings);

static size_t give(character *to, size_t size, const character *from, size_t length) {
    if (length < size) {
        memcpy(to, from, length * sizeof(character));
        to[length] = 0;
    }
    return length + 1;
}

/* The name is the first word: up to the next quote when it begins with one, else up to a blank. */
static const character *behind_name(const character *line, const character **name, size_t *length) {
    if (*line == '"') {
        *name = ++line;
        while (*line != 0 && *line != '"') ++line;
        *length = line - *name;
        return *line == 0 ? line : line + 1;
    }
    *name = line;
    while (CODE(*line) > ' ') ++line;
    *length = line - *name;
    return line;
}

size_t __cdecl SYS(program)(character *to, size_t size) {
    static character file[261];
    const character *name, *line = SYSTEMS(GetCommandLine)();
    size_t length;
    if (line != 0 && *line != 0) {
        behind_name(line, &name, &length);
        return give(to, size, name, length);
    }
    if (SYSTEMS(GetModuleFileName)(0, file, sizeof(file) / sizeof(file[0]) - 1) == 0) file[0] = 0;
    return give(to, size, file, STR(len)(file));
}

character *__cdecl NAMED(_win32_command_line, _win32_wide_command_line)(void) {
    const character *name, *line = SYSTEMS(GetCommandLine)();
    size_t length;
    return line == 0 ? TEXT("") : (character *)behind_name(line, &name, &length);
}

size_t __cdecl SYS(command_line)(character *to, size_t size) {
    const character *line = NAMED(_win32_command_line, _win32_wide_command_line)();
    return give(to, size, line, STR(len)(line));
}

size_t __cdecl SYS(environment)(character *to, size_t size) {
    character *all = NAMED(GetEnvironmentStrings, GetEnvironmentStringsW)();
    const character *at = all;
    size_t length;
    if (all == 0) {
        if (size != 0) *to = 0;
        return 1;
    }
    while (*at != 0) at += STR(len)(at) + 1;
    length = at - all;
    length = give(to, size, all, length);
    SYSTEMS(FreeEnvironmentStrings)(all);
    return length;
}
