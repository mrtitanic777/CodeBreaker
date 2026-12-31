/* _sys_run_list: the functions that objects have in the sections .CRT$X.. */
#include "../../library.h"

/* The linker puts the sections in the order of their names, so that those of the program stand between these. */
#pragma data_seg(".CRT$XIA")
static function first_i = 0;
#pragma data_seg(".CRT$XIZ")
static function last_i = 0;
#pragma data_seg(".CRT$XCA")
static function first_c = 0;
#pragma data_seg(".CRT$XCZ")
static function last_c = 0;
#pragma data_seg(".CRT$XPA")
static function first_p = 0;
#pragma data_seg(".CRT$XPZ")
static function last_p = 0;
#pragma data_seg(".CRT$XTA")
static function first_t = 0;
#pragma data_seg(".CRT$XTZ")
static function last_t = 0;
#pragma data_seg()

void __cdecl _sys_run_list(int which) {
    switch (which) {
    case SYS_FIRST: _initterm(&first_i, &last_i); break;
    case SYS_CONSTRUCTORS: _initterm(&first_c, &last_c); break;
    case SYS_AT_END: _initterm(&first_p, &last_p); break;
    default: _initterm(&first_t, &last_t);
    }
}
