/* spawnlpe: the older name of _spawnlpe */
#include <process.h>
#include "../processes/start.h"

int __cdecl spawnlpe(int mode, const char *path, const char *word, ...) {
    va_list more;
    int result;
    va_start(more, word);
    result = _lib_start_listed(mode, path, word, more, 1, 1);
    va_end(more);
    return result;
}
