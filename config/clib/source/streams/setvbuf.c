/* setvbuf: a stream's buffer chosen */
#include <stdio.h>
#include "streams.h"

int __cdecl setvbuf(FILE *stream, char *buffer, int how, size_t size) { return _lib_set_buffer(stream, buffer, how, size); }
