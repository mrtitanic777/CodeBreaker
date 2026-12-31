/* _sys_on_break _sys_on_fault: what interrupts a program */
#include <float.h>
#include <signal.h>
#include "win32.h"

typedef struct {
    DWORD ExceptionCode, ExceptionFlags;        /* (and more) */
} EXCEPTION_RECORD;
typedef struct {
    EXCEPTION_RECORD *ExceptionRecord;
    void *ContextRecord;
} EXCEPTION_POINTERS;
typedef long(SYSTEM *FILTER)(EXCEPTION_POINTERS *what);
typedef BOOL(SYSTEM *CONTROL)(DWORD what);

API BOOL SYSTEM SetConsoleCtrlHandler(CONTROL handler, BOOL add);
API FILTER SYSTEM SetUnhandledExceptionFilter(FILTER filter);

static int(__cdecl *on_break)(int signal);
static int(__cdecl *on_fault)(int signal, int code);

/* (Windows calls it in a thread of its own) */
static BOOL SYSTEM control(DWORD what) {
    BOOL done = 0;
    if (what <= 1 && on_break != 0) done = (*on_break)(what == 0 ? SIGINT : SIGBREAK);
    _sys_thread_ends();
    return done;
}

int __cdecl _sys_on_break(int(__cdecl *asked)(int signal)) {
    const BOOL was_there = on_break != 0;
    on_break = asked;
    if (was_there == (asked != 0)) return 0;
    return RESULT(SetConsoleCtrlHandler(control, asked != 0));
}

/* For the time that a handler runs: what a number was wrong in, and what Windows says of the fault. */
static int tell(int signal, int code, void *what) {
    const int before = _fpecode;
    void *const other = _pxcptinfoptrs;
    int answer;
    _fpecode = code;
    _pxcptinfoptrs = what;
    answer = (*on_fault)(signal, code);
    _fpecode = before;
    _pxcptinfoptrs = other;
    return answer;
}

/* What nobody in the program caught. */
static long SYSTEM fault(EXCEPTION_POINTERS *what) {
    static const struct {
        DWORD exception;
        int signal, code;
    } known[] = {{0xc0000005UL, SIGSEGV, 0},
                 {0xc000001dUL, SIGILL, 0},
                 {0xc0000096UL, SIGILL, 0},
                 {0xc000008dUL, SIGFPE, _FPE_DENORMAL},
                 {0xc000008eUL, SIGFPE, _FPE_ZERODIVIDE},
                 {0xc000008fUL, SIGFPE, _FPE_INEXACT},
                 {0xc0000090UL, SIGFPE, _FPE_INVALID},
                 {0xc0000091UL, SIGFPE, _FPE_OVERFLOW},
                 {0xc0000092UL, SIGFPE, _FPE_STACKOVERFLOW},
                 {0xc0000093UL, SIGFPE, _FPE_UNDERFLOW}};
    int i;
    for (i = 0; i < (int)(sizeof(known) / sizeof(known[0])); ++i)
        if (known[i].exception == what->ExceptionRecord->ExceptionCode) return tell(known[i].signal, known[i].code, what) ? -1 : 0;
    return 0;
}

void __cdecl _sys_on_fault(int(__cdecl *asked)(int signal, int code)) {
    if (on_fault == 0) SetUnhandledExceptionFilter(fault);
    on_fault = asked;
}
