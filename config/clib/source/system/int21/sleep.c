/* _sys_sleep: nothing for some time */
#include "int21.h"

void __cdecl _sys_sleep(unsigned long milliseconds) {
    const unsigned long from = _sys_ticks();
    while (_sys_ticks() - from < milliseconds) {}
}
