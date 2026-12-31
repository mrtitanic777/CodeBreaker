/* _dos_findfirst _dos_findnext _dos_getfileattr _dos_setfileattr: files by their names, as DOS itself has them */
#include <dos.h>
#include "int21.h"

static unsigned said(int error) {
    if (error != 0) _lib_failed(error);
    return (unsigned)error;
}

/* DOS writes what it finds to an address that is set before; the program's own is set again. */
static unsigned look(unsigned ax, const char *path, unsigned attributes, struct _find_t *found) {
    struct registers before = {0};
    int error;
    before.ax = 0x2f00;
    _int21(&before);
    _int21_at(0x1a00, 0, 0, found, 0);
    error = _int21_at(ax, 0, attributes, path, 0);
    _int21_at(0x1a00, 0, 0, FAR_POINTER(before.es, before.bx), 0);
    return said(error);
}
unsigned __cdecl _dos_findfirst(const char *path, unsigned attributes, struct _find_t *found) { return look(0x4e00, path, attributes, found); }
unsigned __cdecl _dos_findnext(struct _find_t *found) { return look(0x4f00, "", 0, found); }

unsigned __cdecl _dos_getfileattr(const char *path, unsigned *attributes) {
    struct registers r = {0};
    int error;
    r.ax = 0x4300;
    r.ds = SEGMENT_OF(path);
    r.dx = OFFSET_OF(path);
    error = _int21(&r);
    if (error == 0) *attributes = r.cx;
    return said(error);
}
unsigned __cdecl _dos_setfileattr(const char *path, unsigned attributes) { return said(_int21_at(0x4301, 0, attributes, path, 0)); }
