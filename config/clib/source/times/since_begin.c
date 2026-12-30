/* clock: how long the program has been running */
#include "times.h"

static unsigned long began;
static void prepare(void) { began = _sys_ticks(); }
#pragma data_seg(".CRT$XIC")
static function prepares = prepare;
#pragma data_seg()

clock_t __cdecl clock(void) { return (clock_t)(_sys_ticks() - began); }
