/* _chsize: a file made shorter or longer */
#include <io.h>
#include <stdlib.h>
#include "open_files.h"

#ifdef _LIB_16
#define PIECE 128
#else
#define PIECE 512
#endif

/* Longer: with zeros. */
int __cdecl _chsize(int file, long size) {
    static const char zeros[PIECE] = {0};
    struct open_file *f = _lib_file(file);
    ADDRESSED long here, end, place;
    int error;
    if (f == 0) return -1;
    error = _sys_seek(f->handle, 0, 1, &here);
    if (error == 0) error = _sys_seek(f->handle, 0, 2, &end);
    if (error == 0 && size < end) {
        error = _sys_seek(f->handle, size, 0, &place);
        if (error == 0) error = _sys_cut(f->handle);
    }
    while (error == 0 && end < size) {
        ADDRESSED size_t done;
        const long left = size - end;
        const size_t piece = left < (long)sizeof(zeros) ? (size_t)left : sizeof(zeros);
        error = _sys_write(f->handle, zeros, piece, &done);
        end += (long)done;
        if (error == 0 && done < piece) error = 112;
    }
    if (error == 0) error = _sys_seek(f->handle, here, 0, &place);
    return error != 0 ? _lib_no(error) : 0;
}
