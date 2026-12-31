/* _spawnlpe: another program, with variables of its own, looked for in PATH */
#include <process.h>
#include "start.h"

int __cdecl NAMED(_spawnlpe, _wspawnlpe)(int mode, const character *path, const character *word, ...) {
    va_list more;
    int result;
    va_start(more, word);
    result = LIB(start_listed)(mode, path, word, more, 1, 1);
    va_end(more);
    return result;
}
