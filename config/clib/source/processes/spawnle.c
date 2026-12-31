/* _spawnle: another program, with variables of its own */
#include <process.h>
#include "start.h"

int __cdecl _spawnle(int mode, const char *path, const char *word, ...) {
    va_list more;
    int result;
    va_start(more, word);
    result = _lib_start_listed(mode, path, word, more, 1, 0);
    va_end(more);
    return result;
}
