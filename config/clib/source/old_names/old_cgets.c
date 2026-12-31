/* cgets: the older name of _cgets */
#include <conio.h>

char *__cdecl cgets(char *line) { return _cgets(line); }
