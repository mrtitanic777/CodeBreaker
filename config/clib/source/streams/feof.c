/* feof: whether the end was met */
#include <stdio.h>
#include "streams.h"

int __cdecl feof(FILE *stream) { return stream->_flag & _IOEOF; }
