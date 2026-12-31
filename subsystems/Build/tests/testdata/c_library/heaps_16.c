/* What only 16 bits have: the heaps looked at, memory by segment and place, texts and wide characters by far pointers, the old form of numbers, and errors of a device. */
#ifdef _WINDOWS
#include <windows.h>
#endif
#include <dos.h>
#include <errno.h>
#include <malloc.h>
#include <math.h>
#include <memory.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What is shown comes line by line. */
static char line[200];
static void show(const char *format, ...) {
    size_t length;
    va_list more;
    va_start(more, format);
    vsprintf(line + strlen(line), format, more);
    va_end(more);
    length = strlen(line);
    if (length == 0 || line[length - 1] != '\n') return;
    line[length - 1] = 0;
#ifdef _WINDOWS
    MessageBox(0, line, "heaps", 0);
#else
    puts(line);
#endif
    line[0] = 0;
}

static void say(const char *what, int result) {
    static const char *const names[] = {"empty", "good", "bad beginning", "bad node", "end", "bad pointer"};
    if (result < 0 && result >= -6) show("%s: %s\n", what, names[-1 - result]);
    else show("%s: %d\n", what, result);
}

/* The blocks of these sizes, and whether they are in use; others are the library's. */
static void walk(const char *what, int (__cdecl *next)(_HEAPINFO *)) {
    _HEAPINFO at;
    int result, used = 0, unused = 0, wrong = 0;
    at._pentry = 0;
    while ((result = (*next)(&at)) == _HEAPOK) {
        if (at._size == 0x230) {
            if (at._useflag == _USEDENTRY) ++used;
            else ++unused;
        }
        if (at._useflag != _USEDENTRY && at._useflag != _FREEENTRY) ++wrong;
    }
    show("%s: %d in use, %d free, %d wrong, ", what, used, unused, wrong);
    say("then", result);
}

static void heaps(void) {
    char __near *n[4];
    char __far *f[4];
    size_t most;
    int i;
    for (i = 0; i < 4; ++i) {
        n[i] = _nmalloc(0x230);
        f[i] = _fmalloc(0x230);
    }
#ifndef _WINDOWS                        /* (the near heap is Windows' own there) */
    walk("near", _nheapwalk);
#endif
    walk("far", _fheapwalk);
    _nfree(n[1]);
    _ffree(f[2]);
#ifndef _WINDOWS
    walk("near", _nheapwalk);
    say("_nheapset", _nheapset('x'));
    say("_heapset", _heapset('x'));
    show("filled %d, not %d\n", n[1][100] == 'x', n[0][100] != 'x');
#endif
    walk("far", _fheapwalk);
    say("_fheapset", _fheapset('y'));
    show("filled %d, not %d\n", f[2][100] == 'y', f[1][100] != 'y');
    most = _memmax();
    show("_memmax %d, all of it %d, _memavl %d, _freect %d %d\n", most > 20000, _nmalloc(most) != 0, _memavl() < most, _freect(16) < 4000, _freect(60000U));
    most = _stackavail();
    show("_stackavail %d\n", most > 200 && most < 0x4000);
}

static void moved(void) {
    static char from[] = "moved by its place", to[20];
    char __far *a = from, __far *b = to;
    _movedata(_FP_SEG(a), _FP_OFF(a), _FP_SEG(b), _FP_OFF(b), sizeof(from));
    show("%s\n", to);
    b = to + 2;
    _movedata(_FP_SEG(b), _FP_OFF(b), _FP_SEG(a), _FP_OFF(a), 0);
    show("%s\n", from);
}

static void wide(void) {
    static char text[20] = "ab\351";
    static wchar_t all[8];
    int i;
    show("%d %d %d", _fmblen(text, 3), _fmblen("", 3), _fmblen(text, 0));
    show(" %d %d", _fmblen(0, 3), _fmbtowc(all, text + 2, 1));
    show(" %x %d\n", all[0], _fwctomb(text + 5, (wchar_t)0x41));
    show("%c %d", text[5], _fmbstowcs(all, text, 8));
    for (i = 0; i < 4; ++i) show(" %x", all[i]);
    show(" %d", _fwcstombs(text + 8, all, 9));
    show(" [%s]", text + 8);
    show(" %d %d\n", _fmbstowcs(0, "four", 0), _fwcstombs(0, all, 0));
    show("%d %d %d %d\n", mblen(text, 0), mbtowc(all, text, 0), mbstowcs(0, "four", 2), wcstombs(0, all, 2));
}

static void bytes(const void *of, int count) {
    const unsigned char *p = of;
    while (count-- > 0) show(" %02x", *p++);
}
static void old_numbers(void) {
    static const double all[] = {0, 1, -1, 0.1, -3.14159265358979, 1.7e38, 3e38, 1e39, 1e300, 1e-38, 2e-39, 1e-300, 123456789012345678.0};
    int i;
    for (i = 0; i < (int)(sizeof(all) / sizeof(all[0])); ++i) {
        double d = all[i], old = 7, again = 7;
        float f = (float)(i == 7 || i == 8 ? 1 : d), old_f = 7, again_f = 7;
        int result = _dieeetomsbin(&d, &old);
        show("%g: %d", all[i], result);
        if (result == 0) {
            bytes(&old, 8);
            result = _dmsbintoieee(&old, &again);
            show(", %d %.15g", result, again);
        }
        result = _fieeetomsbin(&f, &old_f);
        show("; %d", result);
        if (result == 0) {
            bytes(&old_f, 4);
            result = _fmsbintoieee(&old_f, &again_f);
            show(", %d %.7g", result, again_f);
        }
        show("\n");
    }
}

#ifndef _WINDOWS                        /* (there Windows itself asks what to do) */
static int asked;
static void __far __cdecl resumes(unsigned device, unsigned error, unsigned __far *head) {
    (void)head;
    asked = (int)(error + device % 7);
    _hardresume(_HARDERR_RETRY);
}
static void __far __cdecl goes_back(unsigned device, unsigned error, unsigned __far *head) {
    (void)head;
    asked = (int)(error + device % 5);
    _hardretn(21);
}
static void goes_back_from(int function) {
    int result = 0, carry = 0, kept = 0;
    /* what DOS has on the stack when it finds such an error: the registers of the program that called it, and its own way back */
    _harderr(goes_back);
    __asm {
        push si
        push di
        mov di, 1234h
        pushf
        push cs
        call into_dos
        jmp behind
    into_dos:
        push es
        push ds
        push bp
        push di
        push si
        push dx
        push cx
        push bx
        mov ax, function
        push ax
        mov ax, 8300h
        mov di, 12
        int 24h
    behind:
        mov result, ax
        sbb ax, ax
        mov carry, ax
        mov kept, di
        pop di
        pop si
    }
    show("_hardretn %x: %x %d %x %d\n", function >> 8, result, carry, kept, asked);
}

static void devices(void) {
    static const int functions[] = {0x3d, 0x39, 0x38, 0x36, 0x2f, 0x2a, 0x29, 0x28, 0x27, 0x24, 0x23, 0x22, 0x21, 0x1c, 0x1b, 0x18, 0x17, 0x16, 0x15, 0x14, 0x13, 0x12, 0x11, 0x10, 0x0f, 0x0e, 0x0d, 0x0c, 0x02};
    int i;
    union _REGS in, out;
    _harderr(resumes);
    memset(&in, 0, sizeof(in));
    in.x.ax = 0x1a02;
    in.x.di = 5;
    _int86(0x24, &in, &out);
    show("_hardresume %d %d\n", out.h.al, asked);
    for (i = 0; i < (int)(sizeof(functions) / sizeof(functions[0])); ++i) goes_back_from(functions[i] << 8 | 0x77);
}
#endif

static int all(void) {
    heaps();
    moved();
    wide();
    old_numbers();
#ifndef _WINDOWS
    devices();
#endif
    return 0;
}

#ifdef _WINDOWS
int PASCAL WinMain(HINSTANCE me, HINSTANCE before, LPSTR words, int show_as) { return all(); }
#else
int main(void) { return all(); }
#endif
