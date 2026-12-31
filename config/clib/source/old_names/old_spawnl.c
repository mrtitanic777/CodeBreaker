/* spawnl: the older name of _spawnl */
#include <process.h>
#include "../processes/start.h"

int __cdecl spawnl(int mode, const char *path, const char *word, ...) {
    va_list more;
    int result;
    va_start(more, word);
    result = _lib_start_listed(mode, path, word, more, 0, 0);
    va_end(more);
    return result;
}
