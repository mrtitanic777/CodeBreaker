/* _execle: another program takes the place of this one, with variables of its own */
#include <process.h>
#include "start.h"

int __cdecl _execle(const char *path, const char *word, ...) {
    va_list more;
    int result;
    va_start(more, word);
    result = _lib_start_listed(_P_OVERLAY, path, word, more, 1, 0);
    va_end(more);
    return result;
}
