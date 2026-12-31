/* _lib_wrong _lib_checked: what goes wrong in math.h */
#include <errno.h>
#include <io.h>
#include <stdlib.h>
#include <string.h>
#include "../../math/numbers.h"

/* The libraries for 16 bits had no answer without an end and none that is not a number: they give 0, or the largest number for a
   logarithm. And they say what is wrong, on the error output, when the program has no _matherr of its own. */
real __cdecl _lib_wrong(int type, char *name, real x, real y, real result) {
    static const char *const words[] = {"", "_DOMAIN", "_SING", "_OVERFLOW", "_UNDERFLOW", "_TLOSS", "_PLOSS"};
    ADDRESSED struct _exception e;
    union bits a, b;
    const int is_none = (a.value = x, b.value = y, IS_NONE(a)) || IS_NONE(b);
    if (strcmp(name, NAME("fmod")) == 0) return is_none || IS_ENDLESS(a) ? result : IS_ENDLESS(b) ? x : 0;
    if (IS_ENDLESS(a) && strstr(NAME("floor") " " NAME("ceil"), name) != 0) return x;
    if (is_none && strstr(NAME("floor") " " NAME("ceil") " " NAME("fabs") " " NAME("modf") " " NAME("frexp") " " NAME("ldexp"), name) != 0) return result;
    if (type == _OVERFLOW || type == _UNDERFLOW) return _lib_checked(name, x, y, result);
    if (IS_ENDLESS(a) && strstr(NAME("sin") " " NAME("cos") " " NAME("tan"), name) != 0) type = _TLOSS;
    if (is_none) type = _DOMAIN;
    else if (strncmp(name, "log", 3) == 0) result = -LARGEST;
    else {
        result = 0;
        if (type == _SING) type = _DOMAIN;                      /* (pow of 0) */
    }
    e.type = type;
    e.name = name;
    e.arg1 = x;
    e.arg2 = y;
    e.retval = result;
    if (_matherr(&e) == 0) {
        /* (a program for Windows has no error output) */
        const char *const parts[] = {name, ": ", words[type], " error\n"};
        int i;
        for (i = 0; i < 4 && _osmode != _WIN_MODE; ++i) _write(2, parts[i], (unsigned)strlen(parts[i]));
        errno = type == _DOMAIN ? EDOM : ERANGE;
    }
    return e.retval;
}

/* (they looked at the result of ldexp; and at that of any other function for a long double, which their _matherrl is told, but without words) */
real __cdecl _lib_checked(char *name, real x, real y, real result) {
    union bits b;
    const int is_ldexp = strcmp(name, NAME("ldexp")) == 0;
    b.value = result;
    if (!IS_ENDLESS_OR_NONE(b)) return result;
#ifndef LONG_NUMBERS
    (void)x;
    (void)y;
    if (!is_ldexp) return result;
#endif
    result = IS_NEGATIVE(b) ? -LARGEST : LARGEST;
#ifdef LONG_NUMBERS
    if (!is_ldexp) {
        ADDRESSED struct _exception e;
        e.type = _OVERFLOW;
        e.name = name;
        e.arg1 = x;
        e.arg2 = y;
        e.retval = result;
        if (_matherr(&e) != 0) return e.retval;
        result = e.retval;
    }
#endif
    errno = ERANGE;
    return result;
}
