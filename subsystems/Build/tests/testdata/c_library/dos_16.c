/* DOS as a program reaches it itself: dos.h and bios.h. */
#include <bios.h>
#include <dos.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int calls;
static void (__interrupt __far *before)();
static void __interrupt __far counts(void) { ++calls; }
static void __interrupt __far passes(void) {
    ++calls;
    _chain_intr(before);
}
static void __interrupt __far answers(unsigned es, unsigned ds, unsigned di, unsigned si, unsigned bp, unsigned sp, unsigned bx, unsigned dx, unsigned cx, unsigned ax) { ax = ax + bx + cx + dx + si + di; }

static void interrupts(void) {
    union _REGS r;
    struct _SREGS s;
    struct _DOSERROR e;
    static char folder[70];
    int result;
    r.h.ah = 0x30;
    result = _intdos(&r, &r);
    printf("%x %d ", result, r.x.cflag);
    r.h.ah = 0x3e;
    r.x.bx = 77;
    errno = 0;
    result = _int86(0x21, &r, &r);
    printf("%d %d %d %d ", result, r.x.cflag != 0, errno, _doserrno);
    _segread(&s);
    printf("%d %d ", s.ds == s.ss, s.cs != 0);
    r.x.ax = 0x4700;
    r.h.dl = 0;
    s.ds = (unsigned)((unsigned long)(void __far *)folder >> 16);
    r.x.si = (unsigned)(unsigned long)(void __far *)folder;
    _intdosx(&r, &r, &s);
    printf("%d [%s] ", r.x.cflag, folder);
    printf("%x ", _bdos(0x19, 0, 0) & 0xff);
    before = _dos_getvect(0x61);
    _dos_setvect(0x61, answers);
    r.x.ax = 1, r.x.bx = 20, r.x.cx = 300, r.x.dx = 4000, r.x.si = 5, r.x.di = 60;
    printf("%d ", _int86(0x61, &r, &r));
    printf("%u %u %u %u %u|", r.x.bx, r.x.cx, r.x.dx, r.x.si, r.x.di);
    _dos_setvect(0x62, counts);
    before = _dos_getvect(0x62);
    _dos_setvect(0x63, passes);
    _int86(0x63, &r, &r);
    _disable();
    _enable();
    printf("%d %d %x\n", calls, _dos_getvect(0x63) == (void (__interrupt __far *)())passes, _FP_OFF(before) == (unsigned)(unsigned long)(void __far *)counts);
}

static void files(void) {
    struct _find_t found;
    unsigned done, date, time, attributes;
    int f, g;
    char text[20];
    printf("%u ", _dos_creat("dos.txt", _A_NORMAL, &f));
    printf("%u ", _dos_write(f, "some text", 9, &done));
    printf("%u %ld ", done, _dos_seek(f, 5, 0));
    printf("%u ", _dos_read(f, text, 10, &done));
    printf("%u %.4s ", done, text);
    printf("%u %u ", _dos_setftime(f, 0x1e21, 0x6000), _dos_commit(f));
    printf("%u ", _dos_getftime(f, &date, &time));
    printf("%x %x %u ", date, time, _dos_close(f));
    done = _dos_close(f);
    printf("%u %d ", done, errno);
    printf("%u ", _dos_open("dos.txt", _O_RDONLY, &g));
    _dos_close(g);
    g = 77;
    done = _dos_open("none.txt", _O_RDONLY, &g);
    printf("%u %d %d ", done, errno, g);
    done = _dos_creatnew("dos.txt", _A_NORMAL, &g);
    printf("%u %d\n", done, errno);
    printf("%u ", _dos_setfileattr("dos.txt", _A_RDONLY));
    printf("%u ", _dos_getfileattr("dos.txt", &attributes));
    printf("%x ", attributes & _A_RDONLY);
    _dos_setfileattr("dos.txt", _A_NORMAL);
    printf("%u ", _dos_findfirst("dos.*", _A_NORMAL, &found));
    printf("%s %ld %x %x ", found.name, found.size, found.wr_date, found.wr_time);
    printf("%u ", _dos_findnext(&found));
    done = _dos_findfirst("none.*", _A_NORMAL, &found);
    printf("%u %d\n", done, errno);
    remove("dos.txt");
}

static void system_of(void) {
    unsigned drive, count, segment, most;
    struct _dosdate_t date;
    struct _dostime_t time;
    long ticks = 0;
    unsigned result;
    _dos_getdrive(&drive);
    _dos_setdrive(drive, &count);
    _dos_getdate(&date);
    _dos_gettime(&time);
    printf("%u %u.%u.%u %u %u:%02u\n", drive, date.day, date.month, date.year, date.dayofweek, time.hour, time.minute);
    result = _dos_allocmem(100, &segment);
    printf("%u ", result);
    printf("%d %u ", segment > 0x100, _dos_setblock(50, segment, &most));
    printf("%u ", _dos_freemem(segment));
    result = _dos_allocmem(0xffff, &most);
    printf("%u %d ", result, most > 100 && most < 0xa000);
    printf("%x %u ", _bios_equiplist() & 0x30, _bios_memsize());
    result = _bios_timeofday(_TIME_GETCLOCK, &ticks);
    printf("%u %d\n", result, ticks > 0);
}

int main(void) {
    interrupts();
    files();
    system_of();
    return 0;
}
