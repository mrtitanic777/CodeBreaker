/* system: a command of the system */
#include <stdlib.h>
#include "../character.h"
#include "../library.h"

int __cdecl NAMED(system, _wsystem)(const character *command) {
    ADDRESSED int code;
    int error;
    code = 0;
    error = SYS(run)(command, &code);
    if (command == 0) return error == 0;
    if (error == 0) return code;
    _lib_failed(error);
    return -1;
}
