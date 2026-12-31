/* _sys_attributes _sys_set_attributes _sys_file_of _sys_set_written _sys_delete _sys_rename _sys_make_folder _sys_remove_folder _sys_change_folder _sys_folder _sys_drive _sys_change_drive _sys_disk_space _sys_find _sys_find_next _sys_find_close: files and folders by their names */
#include <string.h>
#include "int21.h"

int __cdecl _sys_attributes(const char *path, unsigned *attributes) {
    struct registers r = {0};
    int error;
    r.ax = 0x4300;
    r.ds = SEGMENT_OF(path);
    r.dx = OFFSET_OF(path);
    error = _int21(&r);
    if (error == 0) *attributes = r.cx & 0x37;
    return error;
}

/* (that it is a folder cannot be changed, nor said) */
int __cdecl _sys_set_attributes(const char *path, unsigned attributes) { return _int21_at(0x4301, 0, attributes & ~SYS_FOLDER, path, 0); }

int __cdecl _sys_file_of(long handle, struct sys_file *file) {
    struct registers r = {0};
    ADDRESSED long here, end;
    int error;
    r.ax = 0x5700;
    r.bx = (unsigned)handle;
    error = _int21(&r);
    if (error == 0) error = _sys_seek(handle, 0, 1, &here);
    if (error == 0) error = _sys_seek(handle, 0, 2, &end);
    if (error == 0) error = _sys_seek(handle, here, 0, &here);
    if (error != 0) return error;
    file->attributes = 0;
    file->size = (unsigned long)end;
    file->name[0] = 0;
    _int21_time(r.dx, r.cx, &file->written);
    file->read.year = file->made.year = 0;
    return 0;
}

int __cdecl _sys_set_written(long handle, const struct sys_time *written) {
    const unsigned date = (unsigned)(written->year - 1980) << 9 | written->month << 5 | written->day;
    return _int21_short(0x5701, (unsigned)handle, written->hour << 11 | written->minute << 5 | written->second / 2, date, 0);
}

int __cdecl _sys_delete(const char *path) { return _int21_at(0x4100, 0, 0, path, 0); }
int __cdecl _sys_make_folder(const char *path) { return _int21_at(0x3900, 0, 0, path, 0); }
int __cdecl _sys_remove_folder(const char *path) { return _int21_at(0x3a00, 0, 0, path, 0); }
int __cdecl _sys_change_folder(const char *path) { return _int21_at(0x3b00, 0, 0, path, 0); }

int __cdecl _sys_rename(const char *from, const char *to) {
    struct registers r = {0};
    r.ax = 0x5600;
    r.ds = SEGMENT_OF(from);
    r.dx = OFFSET_OF(from);
    r.es = SEGMENT_OF(to);
    r.di = OFFSET_OF(to);
    return _int21(&r);
}

size_t __cdecl _sys_folder(int drive, char *to, size_t size) {
    struct registers r = {0};
    ADDRESSED char folder[68];                    /* (DOS's own are at most 67 characters with drive and backslash) */
    size_t length;
    if (drive == 0) drive = _sys_drive();
    folder[0] = (char)('A' + drive - 1);
    folder[1] = ':';
    folder[2] = '\\';
    r.ax = 0x4700;
    r.dx = (unsigned)drive;
    r.ds = SEGMENT_OF(folder);
    r.si = OFFSET_OF(folder + 3);
    if (_int21(&r) != 0) return 0;
    length = strlen(folder);
    if (length < size) strcpy(to, folder);
    return length + 1;
}

int __cdecl _sys_drive(void) {
    ADDRESSED unsigned drive;
    _int21_short(0x1900, 0, 0, 0, &drive);
    return (int)(drive & 0xff) + 1;
}

/* (DOS gives no error for a drive that is not there; the old one then is still in use) */
int __cdecl _sys_change_drive(int drive) {
    if (drive < 1 || drive > 26) return 15;
    _int21_short(0x0e00, 0, 0, (unsigned)drive - 1, 0);
    return _sys_drive() == drive ? 0 : 15;
}

int __cdecl _sys_disk_space(int drive, unsigned long space[4]) {
    struct registers r = {0};
    r.ax = 0x3600;
    r.dx = (unsigned)drive;
    _int21(&r);
    if (r.ax == 0xffff) return 15;
    space[0] = r.dx;
    space[1] = r.bx;
    space[2] = r.ax;
    space[3] = r.cx;
    return 0;
}

/* ---- looking for files. What DOS keeps for a search is the first part of what it finds. */

#pragma pack(1)
struct found {
    char search[21];
    unsigned char attributes;
    unsigned time, date;
    unsigned long size;
    char name[13];
};
#pragma pack()

/* DOS writes what it finds to an address that is set before; the program's own is set again. */
static int look(unsigned ax, const char *path, unsigned attributes, struct found *found, struct sys_file *file) {
    struct registers before = {0};
    int error;
    before.ax = 0x2f00;
    _int21(&before);
    _int21_at(0x1a00, 0, 0, found, 0);
    error = _int21_at(ax, 0, attributes, path, 0);
    _int21_at(0x1a00, 0, 0, FAR_POINTER(before.es, before.bx), 0);
    if (error != 0) return error;
    file->attributes = found->attributes & 0x37;
    file->size = found->size;
    strcpy(file->name, found->name);
    _int21_time(found->date, found->time, &file->written);
    file->read.year = file->made.year = 0;
    return 0;
}

int __cdecl _sys_find(const char *path, unsigned attributes, long *search, struct sys_file *file) {
    struct found *found = _sys_allocate(sizeof(struct found), 0);
    int error;
    if (found == 0) return 8;
    error = look(0x4e00, path, attributes, found, file);
    *search = (long)found;
    if (error != 0) _sys_release(found);
    return error;
}

int __cdecl _sys_find_next(long search, struct sys_file *file) { return look(0x4f00, "", 0, (struct found *)search, file); }

int __cdecl _sys_find_close(long search) {
    _sys_release((struct found *)search);
    return 0;
}
