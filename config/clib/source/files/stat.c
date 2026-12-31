/* _stat _fstat: what is known of a file */
#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include "../character.h"
#include "../times/times.h"
#include "open_files.h"

#define FOR_ALL(what) ((what) | (what) >> 3 | (what) >> 6)

static unsigned short mode(unsigned attributes) {
    unsigned short may = (unsigned short)(attributes & SYS_FOLDER ? _S_IFDIR | _S_IEXEC : _S_IFREG);
    may |= attributes & SYS_READ_ONLY ? _S_IREAD : _S_IREAD | _S_IWRITE;
    return may;
}

/* A program, by the end of its name. */
static int is_program(const character *path) {
    static const char ends[][5] = {".exe", ".com", ".bat", ".cmd"};
    const size_t length = STR(len)(path);
    int i, k;
    if (length < 4) return 0;
    for (i = 0; i < 4; ++i) {
        for (k = 0; k < 4 && (path[length - 4 + k] | (k == 0 ? 0 : 0x20)) == ends[i][k]; ++k) {}
        if (k == 4) return 1;
    }
    return 0;
}

static void fill(struct _stat *about, unsigned dev, unsigned short may, const struct NAMED(sys_file, sys_wide_file) *file) {
    memset(about, 0, sizeof(*about));
    about->st_dev = about->st_rdev = (_dev_t)dev;
    about->st_nlink = 1;
    about->st_mode = (unsigned short)((may & _S_IFMT) | FOR_ALL(may & ~_S_IFMT));
    if (file == 0) return;
    about->st_size = file->size;
    about->st_mtime = _lib_time_of_system(&file->written);
    about->st_atime = file->read.year != 0 ? _lib_time_of_system(&file->read) : about->st_mtime;
    about->st_ctime = file->made.year != 0 ? _lib_time_of_system(&file->made) : about->st_mtime;
}

/* Whether it is the first folder of a drive, which no search finds: "\", "c:\", or a path of dots that leads there. */
static int is_root(const character *path) {
    ADDRESSED unsigned attributes;
    const character *at = path;
    ADDRESSED character here[8];
    if (at[0] != 0 && at[1] == ':') at += 2;
    if (*at == 0) return 0;
    if (SYS(attributes)(path, &attributes) != 0 || !(attributes & SYS_FOLDER)) return 0;
    if ((at[0] == '\\' || at[0] == '/') && at[1] == 0) return 1;
    if (at[STR(spn)(at, TEXT("./\\"))] != 0) return 0;
    return at[0] == '.' && SYS(folder)(at == path ? 0 : (path[0] & ~0x20) - 'A' + 1, here, 8) == 4;
}

int __cdecl NAMED(_stat, _wstat)(const character *path, struct _stat *about) {
    LARGE struct NAMED(sys_file, sys_wide_file) file;
    ADDRESSED long search;
    const int drive = path[0] != 0 && path[1] == ':' ? (path[0] & ~0x20) - 'A' : _sys_drive() - 1;
    if (path[STR(cspn)(path, TEXT("*?"))] != 0) return _lib_no(2);
    if (is_root(path)) {
        memset(&file, 0, sizeof(file));
        file.attributes = SYS_FOLDER;
        file.written.year = 1980;
        file.written.month = file.written.day = 1;
    } else {
        if (SYS(find)(path, SYS_HIDDEN | SYS_SYSTEM | SYS_FOLDER, &search, &file) != 0) return _lib_no(2);
        _sys_find_close(search);
        if (file.written.year == 0) return _lib_no(87);         /* (a device, such as NUL) */
    }
    if (file.attributes & SYS_FOLDER) file.size = 0;
    fill(about, drive, (unsigned short)(mode(file.attributes) | (is_program(path) ? _S_IEXEC : 0)), &file);
    return 0;
}

#ifndef WIDE_TEXT
int __cdecl _fstat(int number, struct _stat *about) {
    struct open_file *f = _lib_file(number);
    LARGE struct sys_file file;
    int kind, error;
    if (f == 0) return -1;
    kind = _sys_kind(f->handle);
    if (kind != SYS_DISK) {
        fill(about, number, (unsigned short)(kind == SYS_PIPE ? _S_IFIFO : _S_IFCHR), 0);
        return 0;
    }
    error = _sys_file_of(f->handle, &file);
    if (error != 0) return _lib_no(error);
    fill(about, 0, mode(file.attributes), &file);
    return 0;
}
#endif
