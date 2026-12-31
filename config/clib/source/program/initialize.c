/* _cinit _initterm _lib_end_first _lib_end_last: the functions that run before main and after it */
#include "../library.h"

#pragma data_seg(".CRT$XIA")
static function first_i = 0;            /* the library's own */
#pragma data_seg(".CRT$XIZ")
static function last_i = 0;
#pragma data_seg(".CRT$XCA")
static function first_c = 0;            /* the constructors of C++ */
#pragma data_seg(".CRT$XCZ")
static function last_c = 0;
#pragma data_seg(".CRT$XPA")
static function first_p = 0;            /* what still may use the library, such as writing its files out */
#pragma data_seg(".CRT$XPZ")
static function last_p = 0;
#pragma data_seg(".CRT$XTA")
static function first_t = 0;            /* the last of all */
#pragma data_seg(".CRT$XTZ")
static function last_t = 0;
#pragma data_seg()

void __cdecl _initterm(function *from, function *to) {
    for (; from < to; ++from)
        if (*from != 0) (**from)();
}

void __cdecl _cinit(void) {
    _initterm(&first_i, &last_i);
    _initterm(&first_c, &last_c);
}

void __cdecl _lib_end_first(void) { _initterm(&first_p, &last_p); }
void __cdecl _lib_end_last(void) { _initterm(&first_t, &last_t); }
