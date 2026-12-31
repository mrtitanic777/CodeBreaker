/* system: a command of the system */
#include <stdlib.h>
#include "../library.h"

int __cdecl system(const char *command) {
    ADDRESSED int code;
    int error;
    code = 0;
    error = _sys_run(command, &code);
    if (command == 0) return error == 0;
    if (error == 0) return code;
    _lib_failed(error);
    return -1;
}
