/* _sys_key _sys_key_waits _sys_show _sys_line: the console, apart from input and output that lead elsewhere */
#include "win32.h"

typedef struct {
    unsigned short EventType;
    BOOL bKeyDown;
    unsigned short wRepeatCount, wVirtualKeyCode, wVirtualScanCode;
    char AsciiChar, second_half;
    DWORD dwControlKeyState;
} INPUT_RECORD;                         /* (one of a key, which is the largest) */

API HANDLE SYSTEM CreateFileA(const char *name, DWORD access, DWORD share, SECURITY_ATTRIBUTES *security, DWORD how, DWORD attributes, HANDLE like);
API BOOL SYSTEM GetConsoleMode(HANDLE console, DWORD *mode);
API BOOL SYSTEM SetConsoleMode(HANDLE console, DWORD mode);
API BOOL SYSTEM ReadConsoleInputA(HANDLE console, INPUT_RECORD *to, DWORD count, DWORD *done);
API BOOL SYSTEM PeekConsoleInputA(HANDLE console, INPUT_RECORD *to, DWORD count, DWORD *done);
API BOOL SYSTEM GetNumberOfConsoleInputEvents(HANDLE console, DWORD *count);
API BOOL SYSTEM ReadConsoleA(HANDLE console, void *to, DWORD count, DWORD *done, void *reserved);
API BOOL SYSTEM WriteConsoleA(HANDLE console, const void *from, DWORD count, DWORD *done, void *reserved);

#define ALT 0x0003                      /* dwControlKeyState */
#define CONTROL 0x000c
#define SHIFT 0x0010
#define ENHANCED 0x0100

static HANDLE keys, screen;

static HANDLE open(HANDLE *kept, const char *name) {
    if (*kept == 0) *kept = CreateFileA(name, 0xc0000000UL, 3, 0, 3, 0, 0);
    return *kept;
}

/* The numbers of keys without a character: as they are, with Shift, with Ctrl, with Alt; 0: nothing. The codes of the PC's BIOS. */
struct numbers {
    unsigned char key, number[4];
};
static const struct numbers others[] = {
    {0x21, {0x49, 0x49, 0x86, 0x99}}, {0x22, {0x51, 0x51, 0x76, 0xa1}}, {0x23, {0x4f, 0x4f, 0x75, 0x9f}}, {0x24, {0x47, 0x47, 0x77, 0x97}},    /* PgUp PgDn End Home */
    {0x25, {0x4b, 0x4b, 0x73, 0x9b}}, {0x26, {0x48, 0x48, 0x8d, 0x98}}, {0x27, {0x4d, 0x4d, 0x74, 0x9d}}, {0x28, {0x50, 0x50, 0x91, 0xa0}},    /* left up right down */
    {0x2d, {0x52, 0x52, 0x92, 0xa2}}, {0x2e, {0x53, 0x53, 0x93, 0xa3}},                                                                        /* Ins Del */
    {0x7a, {0x85, 0x87, 0x89, 0x8b}}, {0x7b, {0x86, 0x88, 0x8a, 0x8c}},                                                                        /* F11 F12 */
};

/* What a key gives: a character, or its number + 0x100 behind a 0, + 0x200 behind an 0xE0; -1: nothing (Shift alone, a key let go). */
static int meaning(const INPUT_RECORD *event) {
    const DWORD with = event->dwControlKeyState;
    const int column = with & ALT ? 3 : with & CONTROL ? 2 : with & SHIFT ? 1 : 0;
    const unsigned key = event->wVirtualKeyCode;
    int i;
    if (event->EventType != 1 || !event->bKeyDown) return -1;
    if (event->AsciiChar != 0) return (unsigned char)event->AsciiChar;
    if (key >= 0x70 && key <= 0x79) {                           /* F1 to F10 */
        static const unsigned char first[4] = {0x3b, 0x54, 0x5e, 0x68};
        return 0x100 + first[column] + (int)key - 0x70;
    }
    for (i = 0; i < (int)(sizeof(others) / sizeof(others[0])); ++i)
        if (others[i].key == key) return (key >= 0x7a || ((with & ENHANCED) && column != 3) ? 0x200 : 0x100) + others[i].number[column];
    if (column == 3 && key >= '0' && key <= '9') return 0x100 + (key == '0' ? 0x81 : 0x78 + (int)key - '1');
    return -1;
}

static int second = -1;                 /* the second half of a key without a character */

int __cdecl _sys_key(void) {
    const HANDLE console = open(&keys, "CONIN$");
    DWORD mode, done;
    INPUT_RECORD event;
    int key = second;
    second = -1;
    if (key != -1) return key;
    if (!GetConsoleMode(console, &mode)) return -1;
    SetConsoleMode(console, 0);         /* (^C is a key here) */
    do
        if (!ReadConsoleInputA(console, &event, 1, &done) || done == 0) break;
    while ((key = meaning(&event)) == -1);
    SetConsoleMode(console, mode);
    if (key < 0x100) return key;
    second = key & 0xff;
    return key < 0x200 ? 0 : 0xe0;
}

int __cdecl _sys_key_waits(void) {
    const HANDLE console = open(&keys, "CONIN$");
    INPUT_RECORD first[16], *events = first;
    DWORD count, done, i;
    int waits = 0;
    if (second != -1) return 1;
    if (!GetNumberOfConsoleInputEvents(console, &count) || count == 0) return 0;
    if (count > 16) {
        events = _sys_allocate(count * sizeof(INPUT_RECORD), 0);
        if (events == 0) events = first, count = 16;
    }
    if (PeekConsoleInputA(console, events, count, &done))
        for (i = 0; i < done && !waits; ++i) waits = meaning(&events[i]) != -1;
    if (events != first) _sys_release(events);
    return waits;
}

int __cdecl _sys_show(char c) {
    DWORD done;
    return WriteConsoleA(open(&screen, "CONOUT$"), &c, 1, &done, 0) && done == 1;
}

/* (all `size` characters are the text's; what has no room stays for the next line) */
int __cdecl _sys_line(char *to, size_t size) {
    const HANDLE console = open(&keys, "CONIN$");
    DWORD mode, length;
    if (!GetConsoleMode(console, &mode)) return -1;
    SetConsoleMode(console, 7);         /* ENABLE_PROCESSED_INPUT, LINE, ECHO */
    if (size == 0 || !ReadConsoleA(console, to, size, &length, 0)) length = 0;
    if (length != 0 && to[length - 1] == '\n') --length;
    if (length != 0 && to[length - 1] == '\r') {
        --length;
        if (length + 1 == size) {       /* (its \n had no room) */
            char end;
            DWORD done;
            ReadConsoleA(console, &end, 1, &done, 0);
        }
    }
    SetConsoleMode(console, mode);
    to[length] = 0;
    return (int)length;
}
