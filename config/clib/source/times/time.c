/* time: the time now */
#include "times.h"

time_t __cdecl time(time_t *too) {
    const time_t now = _lib_now(0, 0);
    if (too != 0) *too = now;
    return now;
}
