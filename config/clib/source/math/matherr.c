/* _matherr: a program that wants to know has its own */
#include "numbers.h"

int __cdecl _matherr(struct _exception *what) {
    return what == 0;                   /* (it never is: errno is set) */
}
