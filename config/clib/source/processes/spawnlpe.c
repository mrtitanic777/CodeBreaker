/* _spawnlpe: another program, with variables of its own, looked for in PATH */
#include <process.h>
#include "start.h"

int __cdecl _spawnlpe(int mode, const char *path, const char *word, ...) {
    va_list more;
    int result;
    va_start(more, word);
    result = _lib_start_listed(mode, path, word, more, 1, 1);
    va_end(more);
    return result;
}
