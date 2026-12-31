/* _execlp: another program takes the place of this one, looked for in PATH */
#include <process.h>
#include "start.h"

int __cdecl NAMED(_execlp, _wexeclp)(const character *path, const character *word, ...) {
    va_list more;
    int result;
    va_start(more, word);
    result = LIB(start_listed)(_P_OVERLAY, path, word, more, 0, 1);
    va_end(more);
    return result;
}
