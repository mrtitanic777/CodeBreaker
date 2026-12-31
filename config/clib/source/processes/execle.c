/* _execle: another program takes the place of this one, with variables of its own */
#include <process.h>
#include "start.h"

int __cdecl NAMED(_execle, _wexecle)(const character *path, const character *word, ...) {
    va_list more;
    int result;
    va_start(more, word);
    result = LIB(start_listed)(_P_OVERLAY, path, word, more, 1, 0);
    va_end(more);
    return result;
}
