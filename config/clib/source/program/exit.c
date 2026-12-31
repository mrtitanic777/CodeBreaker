/* exit: the end of the program, and all that is to be done before it */
#include <stdlib.h>
#include "../library.h"

void __cdecl exit(int code) {
    _cexit();
    _lib_is_over = 1;
    _sys_exit(code);
}
