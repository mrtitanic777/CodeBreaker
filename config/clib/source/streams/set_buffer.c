/* _lib_set_buffer: a stream's buffer chosen */
#include "streams.h"

int __cdecl _lib_set_buffer(FILE *stream, char *buffer, int how, size_t size) {
    if (how != _IONBF && ((how != _IOFBF && how != _IOLBF) || size < 2 || size > 0x7fff0000L / (sizeof(int) == 2 ? 0x10000L : 1))) return -1;
    _lib_hold(stream);
    _lib_flush(stream);
    _lib_drop_buffer(stream);
    size &= ~(size_t)1;
    if (how == _IONBF) {
        stream->_flag |= _IONBF;
        size = 1;
        buffer = (char *)&stream->_charbuf;
    } else if (buffer != 0) {
        stream->_flag |= GIVEN_BUFFER;
    } else {
        buffer = _sys_allocate(size, 0);
        if (buffer == 0) {
            _lib_let_go(stream);
            return -1;
        }
        stream->_flag |= OWN_BUFFER;
    }
    stream->_ptr = stream->_base = buffer;
    stream->_bufsiz = (int)size;
    _lib_let_go(stream);
    return 0;
}
