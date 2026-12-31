/* _HUGE: the number behind all others, HUGE_VAL */

/* (written as the bits of a double, for which C has no constant) */
#include "../library.h"

#ifdef _LIB_16                          /* (the largest number there) */
const unsigned long _LIB_NEAR _HUGE[2] = {0xffffffffUL, 0x7fefffffUL};
#else
const unsigned long _HUGE[2] = {0, 0x7ff00000UL};
#endif
