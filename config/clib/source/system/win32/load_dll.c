/* _loaddll _unloaddll _getdllprocaddr: a DLL, while the program runs */
#include <process.h>
#include "win32.h"

typedef int(__cdecl *any_function)();
API HANDLE SYSTEM LoadLibraryA(const char *name);
API BOOL SYSTEM FreeLibrary(HANDLE library);
API any_function SYSTEM GetProcAddress(HANDLE library, const char *name);

int __cdecl _loaddll(char *name) {
    const HANDLE library = LoadLibraryA(name);
    if (library == 0) _lib_failed(_win32_error());
    return (int)library;
}

int __cdecl _unloaddll(int library) { return RESULT(FreeLibrary((HANDLE)library)); }

int(__cdecl *__cdecl _getdllprocaddr(int library, char *name, int number))() {
    if (name != 0) return number == -1 ? GetProcAddress((HANDLE)library, name) : 0;
    return number >= 0 && number <= 0xffff ? GetProcAddress((HANDLE)library, (const char *)number) : 0;
}
