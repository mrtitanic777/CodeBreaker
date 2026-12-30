/* ferror: whether something failed */
#include <stdio.h>
#include "streams.h"

int __cdecl ferror(FILE *stream) { return stream->_flag & _IOERR; }
