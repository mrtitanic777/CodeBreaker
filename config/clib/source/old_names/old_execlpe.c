/* execlpe: the older name of _execlpe */
#include <process.h>
#include "../processes/start.h"

int __cdecl execlpe(const char *path, const char *word, ...) {
    va_list more;
    int result;
    va_start(more, word);
    result = _lib_start_listed(_P_OVERLAY, path, word, more, 1, 1);
    va_end(more);
    return result;
}
