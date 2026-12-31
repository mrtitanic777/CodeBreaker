/* _execl: another program takes the place of this one */
#include <process.h>
#include "start.h"

int __cdecl _execl(const char *path, const char *word, ...) {
    va_list more;
    int result;
    va_start(more, word);
    result = _lib_start_listed(_P_OVERLAY, path, word, more, 0, 0);
    va_end(more);
    return result;
}
