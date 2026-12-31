/* _osver _winver _winmajor _winminor _sys_begin _sys_exit _sys_number _sys_program _sys_command_line _sys_environment _sys_say _win32_error _win32_command_line: the program */
#include <stdlib.h>
#include <string.h>
#include "win32.h"

API DWORD SYSTEM GetLastError(void);
API DWORD SYSTEM GetVersion(void);
API void SYSTEM ExitProcess(unsigned code);
API DWORD SYSTEM GetCurrentProcessId(void);
API char *SYSTEM GetCommandLineA(void);
API DWORD SYSTEM GetModuleFileNameA(HANDLE module, char *name, DWORD size);
API char *SYSTEM GetEnvironmentStrings(void);
API BOOL SYSTEM FreeEnvironmentStringsA(char *strings);
API HANDLE SYSTEM GetStdHandle(DWORD which);
API BOOL SYSTEM WriteFile(HANDLE file, const void *from, DWORD count, DWORD *written, void *overlapped);

int __cdecl _win32_error(void) {
    const DWORD error = GetLastError();
    return error == 0 ? 31 : (int)error;        /* ERROR_GEN_FAILURE */
}

unsigned int _osver = 0, _winver = 0, _winmajor = 0, _winminor = 0;

void __cdecl _sys_begin(void) {
    const DWORD version = GetVersion();
    _winmajor = version & 0xff;
    _winminor = version >> 8 & 0xff;
    _winver = _winmajor << 8 | _winminor;
    _osver = version >> 16 & 0xffff;
}

void __cdecl _sys_exit(int code) { ExitProcess((unsigned)code); }
int __cdecl _sys_number(void) { return (int)GetCurrentProcessId(); }

static size_t give(char *to, size_t size, const char *from, size_t length) {
    if (length < size) {
        memcpy(to, from, length);
        to[length] = 0;
    }
    return length + 1;
}

/* The name is the first word: up to the next quote when it begins with one, else up to a blank. */
static const char *behind_name(const char *line, const char **name, size_t *length) {
    if (*line == '"') {
        *name = ++line;
        while (*line != 0 && *line != '"') ++line;
        *length = line - *name;
        return *line == 0 ? line : line + 1;
    }
    *name = line;
    while ((unsigned char)*line > ' ') ++line;
    *length = line - *name;
    return line;
}

size_t __cdecl _sys_program(char *to, size_t size) {
    static char file[261];
    const char *name, *line = GetCommandLineA();
    size_t length;
    if (line != 0 && *line != 0) {
        behind_name(line, &name, &length);
        return give(to, size, name, length);
    }
    if (GetModuleFileNameA(0, file, sizeof(file) - 1) == 0) file[0] = 0;
    return give(to, size, file, strlen(file));
}

char *__cdecl _win32_command_line(void) {
    const char *name, *line = GetCommandLineA();
    size_t length;
    return line == 0 ? "" : (char *)behind_name(line, &name, &length);
}

size_t __cdecl _sys_command_line(char *to, size_t size) {
    const char *line = _win32_command_line();
    return give(to, size, line, strlen(line));
}

size_t __cdecl _sys_environment(char *to, size_t size) {
    char *all = GetEnvironmentStrings();
    const char *at = all;
    size_t length;
    if (all == 0) {
        if (size != 0) *to = 0;
        return 1;
    }
    while (*at != 0) at += strlen(at) + 1;
    length = at - all;
    length = give(to, size, all, length);
    FreeEnvironmentStringsA(all);
    return length;
}

/* (A program with windows has no error output, as a rule: there nothing is said, as with Microsoft's.) */
void __cdecl _sys_say(const char *text) {
    DWORD written;
    WriteFile(GetStdHandle((DWORD)-12), text, strlen(text), &written, 0);
}
