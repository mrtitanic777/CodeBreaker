/* _flushall _fcloseall _rmtmp _lib_flush_written: every stream at once */
#include "streams.h"

static int __cdecl flush_written(FILE *stream) { return stream->_flag & _IOWRT ? _lib_flush(stream) : 0; }

/* How many there are, how many were closed. */
int __cdecl _flushall(void) { return _lib_each_stream(_lib_flush, stdin); }
int __cdecl _fcloseall(void) { return _lib_each_stream(_lib_close, &_iob[3]); }

static int count;
static int __cdecl close_and_count(FILE *stream) {
    if (stream->_tmpfname != 0) {
        _lib_close(stream);
        ++count;
    }
    return 0;
}
int __cdecl _rmtmp(void) {
    count = 0;
    _lib_each_stream(close_and_count, stdin);
    return count;
}

int __cdecl _lib_flush_written(void) { return _lib_each_stream(flush_written, stdin) == EOF ? EOF : 0; }

static void at_end(void) {
    _lib_flush_written();
    _rmtmp();
}
#pragma data_seg(".CRT$XPX")
static function ends = at_end;
#pragma data_seg()
