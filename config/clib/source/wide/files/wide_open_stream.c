/* _wfopen _wfsopen _wfreopen _wfdopen _lib_narrow_mode: streams opened by a name of wide characters */
#include <errno.h>
#include <io.h>
#include <share.h>
#include <stdio.h>
#include <wchar.h>
#include "../../streams/streams.h"
#include "wide_open.h"

/* (a mode has ten letters at most: what is behind that says nothing) */
char *__cdecl _lib_narrow_mode(const wchar_t *mode, char to[MODE_SIZE]) {
    int i;
    for (i = 0; i < MODE_SIZE - 1 && mode[i] != 0; ++i) to[i] = (char)(mode[i] < 0x80 ? mode[i] : '?');
    to[i] = 0;
    return to;
}

static FILE *open_it(const wchar_t *path, const wchar_t *mode, int share, FILE *stream) {
    char letters[MODE_SIZE];
    int flags, file = -1;
    const int how = _lib_mode(_lib_narrow_mode(mode, letters), &flags);
    if (how != -1) file = _wsopen(path, how, share, 0600);
    stream->_ptr = stream->_base = 0;
    stream->_cnt = 0;
    return _lib_begin_stream(stream, file, flags);
}

FILE *__cdecl _wfsopen(const wchar_t *path, const wchar_t *mode, int share) {
    FILE *stream = _lib_free_stream(), *opened;
    if (stream == 0) return 0;
    opened = open_it(path, mode, share, stream);
    _lib_let_go(stream);
    return opened;
}

FILE *__cdecl _wfopen(const wchar_t *path, const wchar_t *mode) { return _wfsopen(path, mode, _SH_DENYNO); }

FILE *__cdecl _wfreopen(const wchar_t *path, const wchar_t *mode, FILE *stream) {
    FILE *opened;
    _lib_hold(stream);
    if (stream->_flag & IN_USE) _lib_close(stream);
    opened = open_it(path, mode, _SH_DENYNO, stream);
    _lib_let_go(stream);
    return opened;
}

FILE *__cdecl _wfdopen(int file, const wchar_t *mode) {
    char letters[MODE_SIZE];
    return _fdopen(file, _lib_narrow_mode(mode, letters));
}
