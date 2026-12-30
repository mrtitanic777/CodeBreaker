/* fopen: a stream opened */
#include <share.h>
#include <stdio.h>
#include "streams.h"

FILE *__cdecl fopen(const char *path, const char *mode) { return _fsopen(path, mode, _SH_DENYNO); }
