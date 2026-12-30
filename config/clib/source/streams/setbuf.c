/* setbuf: a stream's buffer of BUFSIZ characters, or none */
#include <stdio.h>
#include "streams.h"

void __cdecl setbuf(FILE *stream, char *buffer) { _lib_set_buffer(stream, buffer, buffer == 0 ? _IONBF : _IOFBF, BUFSIZ); }
