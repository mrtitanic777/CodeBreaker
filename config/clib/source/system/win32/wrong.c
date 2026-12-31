/* _lib_wrong _lib_checked: what goes wrong in math.h */
#include <errno.h>
#include "../../math/numbers.h"

double __cdecl _lib_wrong(int type, char *name, double x, double y, double result) {
    struct _exception e;
    e.type = type;
    e.name = name;
    e.arg1 = x;
    e.arg2 = y;
    e.retval = result;
    if (_matherr(&e) == 0) {
        if (type == _DOMAIN) errno = EDOM;
        else if (type == _SING || type == _OVERFLOW) errno = ERANGE;
    }
    return e.retval;
}

double __cdecl _lib_checked(char *name, double x, double y, double result) {
    union bits b;
    b.value = result;
    if (IS_ENDLESS_OR_NONE(b)) return _lib_wrong(_OVERFLOW, name, x, y, result);
    if ((b.words[1] & 0x7ff00000UL) == 0) return _lib_wrong(_UNDERFLOW, name, x, y, result);
    return result;
}
