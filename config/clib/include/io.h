/* io.h -- files by their numbers, without buffers, and files by their names. */
#ifndef _INC_IO
#define _INC_IO

#include <stddef.h>
#define _WIDE_FILES
#include <_wide.h>

#ifdef __cplusplus
extern "C" {
#endif

int _LIB_CALL _open(const char *path, int how, ...);
int _LIB_CALL _sopen(const char *path, int how, int share, ...);
int _LIB_CALL _creat(const char *path, int may);
int _LIB_CALL _close(int file);
int _LIB_CALL _read(int file, void *to, unsigned int count);
int _LIB_CALL _write(int file, const void *from, unsigned int count);
long _LIB_CALL _lseek(int file, long distance, int from);
long _LIB_CALL _tell(int file);
int _LIB_CALL _eof(int file);
long _LIB_CALL _filelength(int file);
int _LIB_CALL _chsize(int file, long size);
int _LIB_CALL _commit(int file);
int _LIB_CALL _dup(int file);
int _LIB_CALL _dup2(int file, int as);
int _LIB_CALL _setmode(int file, int mode);
int _LIB_CALL _isatty(int file);
int _LIB_CALL _locking(int file, int how, long count);
long _LIB_CALL _get_osfhandle(int file);
int _LIB_CALL _open_osfhandle(long handle, int how);

#ifndef _TIME_T_DEFINED
#define _TIME_T_DEFINED
typedef long time_t;
#endif
#ifndef _FSIZE_T_DEFINED
#define _FSIZE_T_DEFINED
typedef unsigned long _fsize_t;
#endif
#ifndef _FINDDATA_T_DEFINED
#define _FINDDATA_T_DEFINED
struct _finddata_t {
    unsigned attrib;
    time_t time_create;                 /* -1: not known */
    time_t time_access;
    time_t time_write;
    _fsize_t size;
    char name[260];
};
#endif
#define _A_NORMAL 0x00
#define _A_RDONLY 0x01
#define _A_HIDDEN 0x02
#define _A_SYSTEM 0x04
#define _A_SUBDIR 0x10
#define _A_ARCH 0x20
long _LIB_CALL _findfirst(const char *path, struct _finddata_t *found);
int _LIB_CALL _findnext(long search, struct _finddata_t *found);
int _LIB_CALL _findclose(long search);

int _LIB_CALL _access(const char *path, int how);       /* 0 is it there, 2 may it be written, 4 read */
#ifndef _LIB_16
int _LIB_CALL _pipe(int *files, unsigned int size, int how);    /* what is written to files[1] comes out of files[0] */
#endif
char *_LIB_CALL _mktemp(char *name);     /* a name that is not in use: the XXXXXX at its end become other characters */
int _LIB_CALL _chmod(const char *path, int may);
int _LIB_CALL _umask(int may_not);
int _LIB_CALL _unlink(const char *path);
int _LIB_CALL remove(const char *path);
int _LIB_CALL rename(const char *from, const char *to);

#if !__STDC__                           /* the older names */
int _LIB_CALL open(const char *path, int how, ...);
int _LIB_CALL sopen(const char *path, int how, int share, ...);
int _LIB_CALL creat(const char *path, int may);
int _LIB_CALL close(int file);
int _LIB_CALL read(int file, void *to, unsigned int count);
int _LIB_CALL write(int file, const void *from, unsigned int count);
long _LIB_CALL lseek(int file, long distance, int from);
long _LIB_CALL tell(int file);
int _LIB_CALL eof(int file);
long _LIB_CALL filelength(int file);
int _LIB_CALL chsize(int file, long size);
int _LIB_CALL dup(int file);
int _LIB_CALL dup2(int file, int as);
int _LIB_CALL setmode(int file, int mode);
int _LIB_CALL isatty(int file);
int _LIB_CALL locking(int file, int how, long count);
int _LIB_CALL access(const char *path, int how);
char *_LIB_CALL mktemp(char *name);
int _LIB_CALL chmod(const char *path, int may);
int _LIB_CALL umask(int may_not);
int _LIB_CALL unlink(const char *path);
#endif

#ifdef __cplusplus
}
#endif

#endif
