/* _cinit _initterm _lib_end_first _lib_end_last _lib_prepare_threads _lib_prepare_clock _lib_prepare_files _lib_prepare_floating _lib_prepare_characters _lib_end_streams _lib_end_floating _lib_unset: the functions that run before main and after it */
#include "../library.h"

/* (without a value: a source that has one for it takes the place) */
function _lib_prepare_threads, _lib_prepare_clock, _lib_prepare_files, _lib_prepare_floating, _lib_prepare_characters, _lib_end_streams, _lib_end_floating;
char _lib_unset;                        /* what localeconv gives for a number that the country does not say; 0: CHAR_MAX */

void __cdecl _initterm(function *from, function *to) {
    for (; from < to; ++from)
        if (*from != 0) (**from)();
}

static void call(function f) {
    if (f != 0) (*f)();
}

void __cdecl _cinit(void) {
    call(_lib_prepare_threads);
    call(_lib_prepare_clock);
    call(_lib_prepare_files);
    call(_lib_prepare_floating);
    call(_lib_prepare_characters);
    _sys_run_list(SYS_FIRST);
    _sys_run_list(SYS_CONSTRUCTORS);
}

void __cdecl _lib_end_first(void) {
    _sys_run_list(SYS_AT_END);
    call(_lib_end_streams);
}

void __cdecl _lib_end_last(void) {
    _sys_run_list(SYS_LAST);
    call(_lib_end_floating);
}
