/* direct.h -- folders and drives. */
#ifndef _INC_DIRECT
#define _INC_DIRECT

#include <stddef.h>
#define _WIDE_FOLDERS
#include <_wide.h>

#ifdef __cplusplus
extern "C" {
#endif

int _LIB_CALL _mkdir(const char *path);
int _LIB_CALL _rmdir(const char *path);
int _LIB_CALL _chdir(const char *path);
char *_LIB_CALL _getcwd(char *to, int size);        /* null: to the heap, `size` or more */
char *_LIB_CALL _getdcwd(int drive, char *to, int size);
int _LIB_CALL _getdrive(void);                      /* 1: A: */
int _LIB_CALL _chdrive(int drive);

#ifndef _DISKFREE_T_DEFINED
#define _DISKFREE_T_DEFINED
struct _diskfree_t {
    unsigned total_clusters;
    unsigned avail_clusters;
    unsigned sectors_per_cluster;
    unsigned bytes_per_sector;
};
#endif
unsigned _LIB_CALL _getdiskfree(unsigned drive, struct _diskfree_t *space);
#ifndef _LIB_16
unsigned long _LIB_CALL _getdrives(void);       /* a bit for each drive there is; 1: A: */
#endif

#if !__STDC__                           /* the older names */
int _LIB_CALL mkdir(const char *path);
int _LIB_CALL rmdir(const char *path);
int _LIB_CALL chdir(const char *path);
char *_LIB_CALL getcwd(char *to, int size);
#define diskfree_t _diskfree_t
#endif

#ifdef __cplusplus
}
#endif

#endif
