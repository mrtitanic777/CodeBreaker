/* _pipe: two files, of which the first gives what is written to the second */
#include <fcntl.h>
#include <io.h>
#include <stdlib.h>
#include "../../files/open_files.h"
#include "win32.h"

API BOOL SYSTEM CreatePipe(HANDLE *read, HANDLE *write, SECURITY_ATTRIBUTES *security, DWORD size);
API BOOL SYSTEM CloseHandle(HANDLE handle);

int __cdecl _pipe(int *files, unsigned int size, int how) {
    const int is_text = !(how & _O_BINARY) && ((how & _O_TEXT) || _fmode != _O_BINARY);
    const int flags = IS_PIPE | (is_text ? IS_TEXT : 0) | (how & _O_NOINHERIT ? IS_KEPT : 0);
    SECURITY_ATTRIBUTES security;
    HANDLE ends[2];
    security.nLength = sizeof(security);
    security.lpSecurityDescriptor = 0;
    security.bInheritHandle = (how & _O_NOINHERIT) == 0;
    if (!CreatePipe(&ends[0], &ends[1], &security, size)) return _lib_no(_win32_error());
    files[0] = _lib_new_file((long)ends[0], flags);
    files[1] = files[0] == -1 ? -1 : _lib_new_file((long)ends[1], flags);
    if (files[1] != -1) return 0;
    if (files[0] != -1) _close(files[0]);
    else CloseHandle(ends[0]);
    CloseHandle(ends[1]);
    return -1;
}
