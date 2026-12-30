/* tempnam: the older name of _tempnam */
#include <stdio.h>

char *__cdecl tempnam(const char *folder, const char *begins) { return _tempnam(folder, begins); }
