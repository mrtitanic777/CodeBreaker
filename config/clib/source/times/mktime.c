/* mktime: a time from what the clock of the place shows */
#include "times.h"

time_t __cdecl mktime(struct tm *local) { return _lib_make_time(local); }
