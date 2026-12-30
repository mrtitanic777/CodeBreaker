/* fread: members of an array read */
#include <stdio.h>
#include "streams.h"

/* How many are whole. */
size_t __cdecl fread(void *to, size_t size, size_t count, FILE *stream) {
    char *at = to;
    const size_t all = size * count;
    size_t left = all;
    if (all == 0) return 0;
    _lib_hold(stream);
    while (left > 0) {
        if (stream->_cnt > 0) {
            size_t piece = left < (size_t)stream->_cnt ? left : (size_t)stream->_cnt;
            left -= piece;
            stream->_cnt -= (int)piece;
            while (piece-- > 0) *at++ = *stream->_ptr++;
        } else {
            const int c = _filbuf(stream);
            if (c == EOF) break;
            *at++ = (char)c;
            --left;
        }
    }
    _lib_let_go(stream);
    return (all - left) / size;
}
