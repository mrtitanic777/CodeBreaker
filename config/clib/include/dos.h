/* dos.h -- DOS and the processor, as programs of 16 bits reach them. */
#ifndef _INC_DOS
#define _INC_DOS

#include <_library.h>

#ifndef _LIB_16                         /* in 32 bits only this is left of it */
#include <direct.h>
#include <io.h>

#ifdef __cplusplus
extern "C" {
#endif
/* Interrupts off and on. Windows NT does that for no program: they end in an exception there. */
void _LIB_CALL _disable(void);
void _LIB_CALL _enable(void);
#ifdef __cplusplus
}
#endif
#else

#ifdef __cplusplus
extern "C" {
#endif

/* The registers, whole and in halves. */
struct _WORDREGS {
    unsigned int ax, bx, cx, dx, si, di;
    unsigned int cflag;                 /* not 0: the carry flag was set, which means an error with many functions */
};
struct _BYTEREGS {
    unsigned char al, ah, bl, bh, cl, ch, dl, dh;
};
union _REGS {
    struct _WORDREGS x;
    struct _BYTEREGS h;
};
struct _SREGS {
    unsigned int es, cs, ss, ds;
};

struct _DOSERROR {
    int exterror;
    char errclass, action, locus;
};

struct _find_t {
    char reserved[21];                  /* DOS's own, for _dos_findnext */
    char attrib;
    unsigned wr_time, wr_date;
    long size;
    char name[13];
};

struct _dosdate_t {
    unsigned char day, month;           /* from 1 */
    unsigned int year;                  /* from 1980 */
    unsigned char dayofweek;            /* 0: Sunday */
};
struct _dostime_t {
    unsigned char hour, minute, second, hsecond;
};

#ifndef _DISKFREE_T_DEFINED
#define _DISKFREE_T_DEFINED
struct _diskfree_t {
    unsigned total_clusters;
    unsigned avail_clusters;
    unsigned sectors_per_cluster;
    unsigned bytes_per_sector;
};
#endif

/* What a file is. */
#define _A_NORMAL 0x00
#define _A_RDONLY 0x01
#define _A_HIDDEN 0x02
#define _A_SYSTEM 0x04
#define _A_VOLID 0x08                   /* the name of the disk */
#define _A_SUBDIR 0x10
#define _A_ARCH 0x20

/* What a function set by _harderr answers DOS. */
#define _HARDERR_IGNORE 0
#define _HARDERR_RETRY 1
#define _HARDERR_ABORT 2
#define _HARDERR_FAIL 3

/* The two halves of a far pointer, which may be changed, too; and one made of them. */
#define _FP_SEG(pointer) (((unsigned __far *)&(pointer))[1])
#define _FP_OFF(pointer) (((unsigned __far *)&(pointer))[0])
#define _MK_FP(segment, offset) ((void __far *)((unsigned long)(unsigned)(segment) << 16 | (unsigned)(offset)))

typedef void (__cdecl __interrupt __far *_LIB_VECTOR)();

extern unsigned int __near __cdecl _osversion;

/* An interrupt. The result is ax; `out` gets all registers, and may be `in`. _bdos: 21h alone, with dx and al. */
int __cdecl _int86(int number, union _REGS *in, union _REGS *out);
int __cdecl _int86x(int number, union _REGS *in, union _REGS *out, struct _SREGS *segments);
int __cdecl _intdos(union _REGS *in, union _REGS *out);
int __cdecl _intdosx(union _REGS *in, union _REGS *out, struct _SREGS *segments);
int __cdecl _bdos(int function, unsigned int dx, unsigned int al);
void __cdecl _segread(struct _SREGS *segments);
int __cdecl _dosexterr(struct _DOSERROR *error);

void __cdecl _disable(void);
void __cdecl _enable(void);
_LIB_VECTOR __cdecl _dos_getvect(unsigned number);
void __cdecl _dos_setvect(unsigned number, _LIB_VECTOR handler);

/* Those with a result give 0, or DOS's number of the error. */
unsigned __cdecl _dos_open(const char *path, unsigned how, int *file);
unsigned __cdecl _dos_creat(const char *path, unsigned attributes, int *file);
unsigned __cdecl _dos_creatnew(const char *path, unsigned attributes, int *file);
unsigned __cdecl _dos_close(int file);
unsigned __cdecl _dos_commit(int file);
unsigned __cdecl _dos_read(int file, void __far *to, unsigned count, unsigned *done);
unsigned __cdecl _dos_write(int file, const void __far *from, unsigned count, unsigned *done);
unsigned long __cdecl _dos_seek(int file, unsigned long distance, int from);
unsigned __cdecl _dos_lock(int file, int is_unlocked, unsigned long place, unsigned long length);

unsigned __cdecl _dos_findfirst(const char *path, unsigned attributes, struct _find_t *found);
unsigned __cdecl _dos_findnext(struct _find_t *found);
unsigned __cdecl _dos_getfileattr(const char *path, unsigned *attributes);
unsigned __cdecl _dos_setfileattr(const char *path, unsigned attributes);
unsigned __cdecl _dos_getftime(int file, unsigned *date, unsigned *time);
unsigned __cdecl _dos_setftime(int file, unsigned date, unsigned time);

void __cdecl _dos_getdrive(unsigned *drive);                    /* 1: A: */
void __cdecl _dos_setdrive(unsigned drive, unsigned *count);
unsigned __cdecl _dos_getdiskfree(unsigned drive, struct _diskfree_t *space);

void __cdecl _dos_getdate(struct _dosdate_t *date);
unsigned __cdecl _dos_setdate(struct _dosdate_t *date);
void __cdecl _dos_gettime(struct _dostime_t *time);
unsigned __cdecl _dos_settime(struct _dostime_t *time);

/* For programs of DOS alone. Memory counts in units of 16 bytes. */
unsigned __cdecl _dos_allocmem(unsigned size, unsigned *segment);       /* with an error `segment` gets the largest size there is */
unsigned __cdecl _dos_freemem(unsigned segment);
unsigned __cdecl _dos_setblock(unsigned size, unsigned segment, unsigned *most);
void __cdecl _dos_keep(unsigned code, unsigned size);                   /* the program ends, and `size` of it stays */
void __cdecl _chain_intr(_LIB_VECTOR handler);                          /* a handler goes on as another one */
/* `handler` is called when a disk or a printer does not answer. It ends with _hardresume, one of _HARDERR_..., or with _hardretn: the call of DOS that the
   program made gives `error`. It may call DOS with the functions up to 0Ch alone. */
void __cdecl _harderr(void (__far __cdecl *handler)(unsigned device, unsigned error, unsigned __far *driver));
void __cdecl _hardresume(int answer);
void __cdecl _hardretn(int error);

#if !__STDC__                           /* the older names */
#define WORDREGS _WORDREGS
#define BYTEREGS _BYTEREGS
#define REGS _REGS
#define SREGS _SREGS
#define DOSERROR _DOSERROR
#define find_t _find_t
#define dosdate_t _dosdate_t
#define dostime_t _dostime_t
#define diskfree_t _diskfree_t
#define FP_SEG _FP_SEG
#define FP_OFF _FP_OFF
#define MK_FP _MK_FP
int __cdecl int86(int number, union _REGS *in, union _REGS *out);
int __cdecl int86x(int number, union _REGS *in, union _REGS *out, struct _SREGS *segments);
int __cdecl intdos(union _REGS *in, union _REGS *out);
int __cdecl intdosx(union _REGS *in, union _REGS *out, struct _SREGS *segments);
int __cdecl bdos(int function, unsigned int dx, unsigned int al);
void __cdecl segread(struct _SREGS *segments);
int __cdecl dosexterr(struct _DOSERROR *error);
#endif

#ifdef __cplusplus
}
#endif

#endif

#endif
