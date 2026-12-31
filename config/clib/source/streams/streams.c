/* _iob _lib_beside _lib_hold _lib_let_go _lib_free_stream _lib_each_stream: all streams there are */
#include "streams.h"

FILE _LIB_NEAR _iob[_NFILE] = {
    {0, 0, 0, _IOREAD, 0},
    {0, 0, 0, _IOWRT, 1},
    {0, 0, 0, _IOWRT | _IONBF, 2},
};

/* The streams behind the first twenty. */
struct more {
    struct more *next;
    FILE streams[_NFILE];
    struct beside beside[_NFILE];
};
static struct beside beside[_NFILE], other;
static struct more *more;
static long lock;

struct beside *__cdecl _lib_beside(FILE *stream) {
    struct more *m;
    if (stream >= _iob && stream < _iob + _NFILE) return &beside[stream - _iob];
    for (m = more; m != 0; m = m->next)
        if (stream >= m->streams && stream < m->streams + _NFILE) return &m->beside[stream - m->streams];
    return &other;                           /* (a text of sscanf, and a stream that the program made up) */
}

#ifdef _SYS_HAS_THREADS
void __cdecl _lib_hold(FILE *stream) {
    struct beside *holder = _lib_beside(stream);
    struct thread *me = _sys_thread();
    if (holder == &other) return;
    if (holder->thread != me) {
        _sys_lock(&holder->lock);
        holder->thread = me;
    }
    ++holder->times;
}

void __cdecl _lib_let_go(FILE *stream) {
    struct beside *holder = _lib_beside(stream);
    if (holder == &other || --holder->times != 0) return;
    holder->thread = 0;
    _sys_unlock(&holder->lock);
}
#else                                   /* (nobody else is there) */
void __cdecl _lib_hold(FILE *stream) { (void)stream; }
void __cdecl _lib_let_go(FILE *stream) { (void)stream; }
#endif

/* The stream after this one, the first for null; null after the last. */
static FILE *after(FILE *stream) {
    struct more *m;
    if (stream == 0) return _iob;
    if (stream >= _iob && stream < _iob + _NFILE) {
        if (stream + 1 < _iob + _NFILE) return stream + 1;
        return more != 0 ? more->streams : 0;
    }
    for (m = more; m != 0; m = m->next)
        if (stream >= m->streams && stream < m->streams + _NFILE) {
            if (stream + 1 < m->streams + _NFILE) return stream + 1;
            return m->next != 0 ? m->next->streams : 0;
        }
    return 0;
}

FILE *__cdecl _lib_free_stream(void) {
    FILE *stream;
    _sys_lock(&lock);
    for (stream = after(0); stream != 0; stream = after(stream)) {
        if (stream->_flag & IN_USE) continue;
        _lib_hold(stream);
        if (!(stream->_flag & IN_USE)) break;
        _lib_let_go(stream);            /* (freopen of another thread was at it) */
    }
    if (stream == 0) {
        struct more *made = _sys_allocate(sizeof(struct more), 1);
        if (made != 0) {
            struct more **end = &more;
            while (*end != 0) end = &(*end)->next;
            *end = made;
            stream = made->streams;
            _lib_hold(stream);
        }
    }
    if (stream != 0) {
        stream->_ptr = stream->_base = 0;
        stream->_cnt = 0;
        stream->_flag = _IORW;          /* (taken; whoever asked says what it is) */
        stream->_file = -1;
        _lib_beside(stream)->temporary = 0;
        _lib_beside(stream)->commits = 0;
    }
    _sys_unlock(&lock);
    return stream;
}

int __cdecl _lib_each_stream(int (__cdecl *f)(FILE *stream), FILE *from) {
    int times = 0, failed = 0;
    FILE *stream;
    for (stream = from; stream != 0; stream = after(stream)) {
        if (!(stream->_flag & IN_USE)) continue;
        _lib_hold(stream);
        if (stream->_flag & IN_USE) {
            if ((*f)(stream) == 0) ++times;
            else failed = 1;
        }
        _lib_let_go(stream);
    }
    return failed ? EOF : times;
}
