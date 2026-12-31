/* difftime: the seconds between two times */
#include <time.h>

double __cdecl difftime(time_t later, time_t earlier) { return (double)later - (double)earlier; }
