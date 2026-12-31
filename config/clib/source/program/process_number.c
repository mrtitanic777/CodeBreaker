/* _getpid: the program's number */
#include <process.h>
#include "../library.h"

int __cdecl _getpid(void) { return _sys_number(); }
