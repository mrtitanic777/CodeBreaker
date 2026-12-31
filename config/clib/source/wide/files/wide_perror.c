/* _wperror: the last error in words, to the error output */
#include <errno.h>
#include <io.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* (a byte for each character, as in all files of text; one that has none is a "?") */
void __cdecl _wperror(const wchar_t *before) {
    const int error = errno;
    const char *const words = _sys_errlist[error < 0 || error > _sys_nerr ? _sys_nerr : error];
    if (before != 0 && *before != 0) {
        for (; *before != 0; ++before) {
            const char c = (char)(*before < 0x100 ? *before : '?');
            _write(2, &c, 1);
        }
        _write(2, ": ", 2);
    }
    _write(2, words, strlen(words));
    _write(2, "\n", 1);
}
