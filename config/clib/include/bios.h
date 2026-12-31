/* bios.h -- the BIOS of a PC, for programs of 16 bits. */
#ifndef _INC_BIOS
#define _INC_BIOS

#include <_library.h>

#ifndef _LIB_16
#error bios.h is for programs of 16 bits
#endif

#ifdef __cplusplus
extern "C" {
#endif

unsigned __cdecl _bios_equiplist(void);         /* what the computer has, a bit or two each */
unsigned __cdecl _bios_memsize(void);           /* KB below 640 */

/* The clock: 18.2 times a second. */
#define _TIME_GETCLOCK 0                        /* the result: a day ended since the last question */
#define _TIME_SETCLOCK 1
unsigned __cdecl _bios_timeofday(unsigned service, long *ticks);

/* The keyboard: the character below, the key's number above; 0x10 and more for keyboards with 101 keys. */
#define _KEYBRD_READ 0
#define _KEYBRD_READY 1                         /* the key that _KEYBRD_READ would give, 0: none */
#define _KEYBRD_SHIFTSTATUS 2
#define _NKEYBRD_READ 0x10
#define _NKEYBRD_READY 0x11
#define _NKEYBRD_SHIFTSTATUS 0x12
unsigned __cdecl _bios_keybrd(unsigned service);

#define _PRINTER_WRITE 0
#define _PRINTER_INIT 1
#define _PRINTER_STATUS 2
unsigned __cdecl _bios_printer(unsigned service, unsigned printer, unsigned data);

#define _COM_INIT 0
#define _COM_SEND 1
#define _COM_RECEIVE 2
#define _COM_STATUS 3
#define _COM_CHR7 2
#define _COM_CHR8 3
#define _COM_STOP1 0
#define _COM_STOP2 4
#define _COM_NOPARITY 0
#define _COM_ODDPARITY 8
#define _COM_SPACEPARITY 16
#define _COM_EVENPARITY 24
#define _COM_110 0
#define _COM_150 32
#define _COM_300 64
#define _COM_600 96
#define _COM_1200 128
#define _COM_2400 160
#define _COM_4800 192
#define _COM_9600 224
unsigned __cdecl _bios_serialcom(unsigned service, unsigned port, unsigned data);

struct _diskinfo_t {
    unsigned drive, head, track, sector, nsectors;
    void __far *buffer;
};
#define _DISK_RESET 0
#define _DISK_STATUS 1
#define _DISK_READ 2
#define _DISK_WRITE 3
#define _DISK_VERIFY 4
#define _DISK_FORMAT 5
unsigned __cdecl _bios_disk(unsigned service, struct _diskinfo_t *what);        /* the state above, the count of sectors below */

#if !__STDC__                                   /* the older name */
#define diskinfo_t _diskinfo_t
#endif

#ifdef __cplusplus
}
#endif

#endif
