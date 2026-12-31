/* _read _write _lseek _tell _eof _filelength _commit _locking: open files read and written */
#include <errno.h>
#include <io.h>
#include <stdlib.h>
#include <string.h>
#include <sys/locking.h>
#include "open_files.h"

/* (in 16 bits it is taken from the data segment) */
#ifdef _LIB_16
#define PIECE 256
#else
#define PIECE 512
#endif
#define MARK 0x1a                       /* ^Z, the end of a text */

/* What was read as a text: CR and LF are LF, and a ^Z is the end. `count` is not 0. */
static int as_text(struct open_file *f, char *text, size_t count, size_t *kept) {
    size_t from, to = 0;
    for (from = 0; from < count; ++from) {
        char c = text[from];
        if (c == MARK) {
            if (!(f->flags & IS_DEVICE)) f->flags |= AT_END;
            break;
        }
        if (c == '\r') {
            if (from + 1 < count) {
                if (text[from + 1] == '\n') c = text[++from];
            } else {
                /* The last one: is an LF behind it? In a file that one is left for the next call, unless this one had nothing to give. */
                ADDRESSED char next;
                ADDRESSED size_t read;
                ADDRESSED long place;
                int error;
                read = 0;
                error = _sys_read(f->handle, &next, 1, &read);
                if (error != 0) return error;
                if (read == 1 && next == '\n' && (to == 0 || (f->flags & (IS_DEVICE | IS_PIPE)))) {
                    c = next;
                    ++f->taken;
                } else if (read == 1) {
                    if (f->flags & (IS_DEVICE | IS_PIPE)) {
                        f->has_next = 1;
                        f->next = (unsigned char)next;
                    } else if ((error = _sys_seek(f->handle, -1, 1, &place)) != 0) {
                        return error;
                    }
                    if (next == '\n') break;
                }
            }
        }
        text[to++] = c;
    }
    *kept = to;
    return 0;
}

int __cdecl _read(int file, void *to, unsigned int count) {
    struct open_file *f = _lib_file(file);
    char *text = to;
    ADDRESSED size_t have, read;
    int error;
    have = read = 0;
    if (f == 0) return -1;
    f->taken = 0;
    if (count == 0 || (f->flags & AT_END)) return 0;
    if (f->has_next) {
        f->has_next = 0;
        text[have++] = (char)f->next;
    }
    if (have < count) {
        error = _sys_read(f->handle, text + have, count - have, &read);
        if (error == 5) {               /* (a file that is open for writing alone) */
            _doserrno = 5;
            errno = EBADF;
            return -1;
        }
        if (error != 0) return _lib_no(error);
        have += read;
    }
    f->taken = have;
    if (have != 0 && (f->flags & IS_TEXT)) {
        error = as_text(f, text, have, &have);
        if (error != 0) return _lib_no(error);
    }
    return (int)have;
}

int __cdecl _write(int file, const void *from, unsigned int count) {
    struct open_file *f = _lib_file(file);
    const char *text = from;
    size_t taken = 0;
    ADDRESSED size_t done;
    int error = 0;
    if (f == 0) return -1;
    if (count == 0) return 0;
    if (f->flags & APPENDS) {
        ADDRESSED long place;
        _sys_seek(f->handle, 0, 2, &place);
    }
    if (f->flags & IS_TEXT) {
        LARGE char line[PIECE];
        while (taken < count && error == 0) {
            /* a piece with CR before each LF; how much of it was written says how much of the text was */
            size_t length = 0, begin = taken;
            while (taken < count && length < sizeof(line) - 1) {
                if (text[taken] == '\n') line[length++] = '\r';
                line[length++] = text[taken++];
            }
            error = _sys_write(f->handle, line, length, &done);
            if (done < length) {
                size_t used = 0;
                for (taken = begin; used + (text[taken] == '\n' ? 2 : 1) <= done; ++taken) used += text[taken] == '\n' ? 2 : 1;
                break;
            }
        }
    } else {
        error = _sys_write(f->handle, text, count, &done);
        taken = done;
    }
    if (taken != 0) return (int)taken;
    if (error == 5) {                   /* (a file that is open for reading alone) */
        _doserrno = 5;
        errno = EBADF;
        return -1;
    }
    if (error != 0) return _lib_no(error);
    if ((f->flags & IS_DEVICE) && *text == MARK) return 0;
    _doserrno = 0;
    errno = ENOSPC;
    return -1;
}

long __cdecl _lseek(int file, long distance, int from) {
    struct open_file *f = _lib_file(file);
    ADDRESSED long place;
    int error;
    if (f == 0) return -1;
    error = _sys_seek(f->handle, distance, from, &place);
    if (error != 0) return _lib_no(error);
    f->flags &= ~AT_END;
    return place;
}

long __cdecl _tell(int file) { return _lseek(file, 0, 1); }

long __cdecl _filelength(int file) {
    struct open_file *f = _lib_file(file);
    ADDRESSED long here, end, back;
    int error;
    if (f == 0) return -1;
    error = _sys_seek(f->handle, 0, 1, &here);
    if (error == 0) error = _sys_seek(f->handle, 0, 2, &end);
    if (error == 0 && here != end) error = _sys_seek(f->handle, here, 0, &back);
    return error != 0 ? _lib_no(error) : end;
}

int __cdecl _eof(int file) {
    struct open_file *f = _lib_file(file);
    ADDRESSED long here, end, back;
    int error;
    if (f == 0) return -1;
    error = _sys_seek(f->handle, 0, 1, &here);
    if (error == 0) error = _sys_seek(f->handle, 0, 2, &end);
    if (error == 0 && here != end) error = _sys_seek(f->handle, here, 0, &back);
    return error != 0 ? _lib_no(error) : here == end;
}

int __cdecl _commit(int file) {
    struct open_file *f = _lib_file(file);
    int error;
    if (f == 0) return -1;
    error = _sys_flush(f->handle);
    return error != 0 ? _lib_no(error) : 0;
}

/* From where the file is read or written. _LK_LOCK asks ten times, a second apart. */
int __cdecl _locking(int file, int how, long count) {
    struct open_file *f = _lib_file(file);
    int error, i;
    ADDRESSED long place;
    if (f == 0) return -1;
    error = _sys_seek(f->handle, 0, 1, &place);
    for (i = 0; error == 0; ++i) {
        error = _sys_lock_part(f->handle, place, count, how != _LK_UNLCK);
        if (error == 0) return 0;
        if ((how == _LK_LOCK || how == _LK_RLCK) && i < 9) {
            _sys_sleep(1000);
            error = 0;
        } else if (how == _LK_LOCK || how == _LK_RLCK) {
            _doserrno = error;
            errno = EDEADLOCK;
            return -1;
        }
    }
    return _lib_no(error);
}
