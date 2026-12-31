/* spawnle: the older name of _spawnle */
#include <process.h>
#include "../processes/start.h"

int __cdecl spawnle(int mode, const char *path, const char *word, ...) {
    va_list more;
    int result;
    va_start(more, word);
    result = _lib_start_listed(mode, path, word, more, 1, 0);
    va_end(more);
    return result;
}
