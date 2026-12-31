/* _lib_wrong _lib_checked: what goes wrong in math.h */
#include <errno.h>
#include <io.h>
#include <stdlib.h>
#include <string.h>
#include "../../math/numbers.h"

/* The libraries for 16 bits had no answer without an end and none that is not a number: they give 0, or the largest number for a
   logarithm. And they say what is wrong, on the error output, when the program has no _matherr of its own. */
double __cdecl _lib_wrong(int type, char *name, double x, double y, double result) {
    static const char *const words[] = {"", "_DOMAIN", "_SING", "_OVERFLOW", "_UNDERFLOW", "_TLOSS", "_PLOSS"};
    ADDRESSED struct _exception e;
    union bits a, b;
    const int is_none = (a.value = x, b.value = y, IS_NONE(a)) || IS_NONE(b);
    if (strcmp(name, "fmod") == 0) return is_none || IS_ENDLESS(a) ? result : IS_ENDLESS(b) ? x : 0;
    if (IS_ENDLESS(a) && strstr("floor ceil", name) != 0) return x;
    if (is_none && strstr("floor ceil fabs modf frexp ldexp", name) != 0) return result;
    if (type == _OVERFLOW || type == _UNDERFLOW) return result;
    if (IS_ENDLESS(a) && strstr("sin cos tan", name) != 0) type = _TLOSS;
    if (is_none) type = _DOMAIN;
    else if (strncmp(name, "log", 3) == 0) result = -HUGE_VAL;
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

/* (they looked at no result but that of ldexp) */
double __cdecl _lib_checked(char *name, double x, double y, double result) {
    union bits b;
    (void)x;
    (void)y;
    b.value = result;
    if (strcmp(name, "ldexp") != 0 || !IS_ENDLESS_OR_NONE(b)) return result;
    errno = ERANGE;
    return IS_NEGATIVE(b) ? -HUGE_VAL : HUGE_VAL;
}
