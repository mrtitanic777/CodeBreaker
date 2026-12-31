/* _wpopen: a command that runs beside the program, with a stream to it or from it */
#include <process.h>
#include <stdio.h>
#include <wchar.h>
#include "../../system/win32/command.h"
#include "../files/wide_open.h"

static int __cdecl starts(const void *text) {
    const wchar_t *shell = _wgetenv(L"COMSPEC");
    if (shell == 0) shell = L"cmd.exe";
    return _wspawnlp(_P_NOWAIT, shell, shell, L"/c", (const wchar_t *)text, (wchar_t *)0);
}

FILE *__cdecl _wpopen(const wchar_t *text, const wchar_t *mode) {
    char letters[MODE_SIZE];
    return _lib_open_command(text, _lib_narrow_mode(mode, letters), starts);
}
