/* _spawnle: another program, with variables of its own */
#include <process.h>
#include "start.h"

int __cdecl NAMED(_spawnle, _wspawnle)(int mode, const character *path, const character *word, ...) {
    va_list more;
    int result;
    va_start(more, word);
    result = LIB(start_listed)(mode, path, word, more, 1, 0);
    va_end(more);
    return result;
}
