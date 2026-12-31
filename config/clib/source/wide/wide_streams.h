/* wide_streams.h -- wide characters of streams. In a file of text each is one byte, as wctomb gives it; in a binary one it is two, the lower first. */
#ifndef WIDE_STREAMS_H
#define WIDE_STREAMS_H

#include <wchar.h>
#include "../streams/streams.h"

/* These want the stream held. EOF is -1 here, which no character is. */
int __cdecl _lib_get_wide(FILE *stream);
int __cdecl _lib_unget_wide(int c, FILE *stream);
/* So many of `count` were written. One that has no byte is an error: EILSEQ. */
size_t __cdecl _lib_write_wide(const wchar_t *from, size_t count, FILE *stream);

#endif
