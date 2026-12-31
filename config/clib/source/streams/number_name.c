/* _lib_number_name: names for files that are not there */
#include "../library.h"
#include "names.h"

/* As long as there is such a file, the next number. */
static long last;
char *__cdecl _lib_number_name(char *to) {
    unsigned long number;
    size_t n = 0;
    static long lock;
    _sys_lock(&lock);
    if (last == 0) last = (long)(_sys_ticks() & 0xffffffUL) + 1;
    number = (unsigned long)last++;
    _sys_unlock(&lock);
    do to[n++] = "0123456789abcdefghijklmnopqrstuvwxyz"[number % 36]; while ((number /= 36) != 0 && n < 7);
    to[n] = 0;
    return to;
}
