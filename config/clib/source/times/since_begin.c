/* clock: how long the program has been running */
#include "times.h"

static unsigned long began;
static void prepare(void) { began = _sys_ticks(); }
function _lib_prepare_clock = prepare;

clock_t __cdecl clock(void) { return (clock_t)(_sys_ticks() - began); }
