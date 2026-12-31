/* execle: the older name of _execle */
#include <process.h>
#include "../processes/start.h"

int __cdecl execle(const char *path, const char *word, ...) {
    va_list more;
    int result;
    va_start(more, word);
    result = _lib_start_listed(_P_OVERLAY, path, word, more, 1, 0);
    va_end(more);
    return result;
}
