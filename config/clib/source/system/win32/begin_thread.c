/* _beginthread _beginthreadex _endthread _endthreadex: threads that use the library */
#include <errno.h>
#include <process.h>
#include "win32.h"

typedef DWORD(SYSTEM *THREAD)(void *argument);

API HANDLE SYSTEM CreateThread(SECURITY_ATTRIBUTES *security, DWORD stack, THREAD start, void *argument, DWORD how, DWORD *number);
API DWORD SYSTEM ResumeThread(HANDLE thread);
API void SYSTEM ExitThread(DWORD code);
API BOOL SYSTEM CloseHandle(HANDLE handle);

#define WAITS 4                         /* CREATE_SUSPENDED */

/* What a thread is told; it gives the memory back itself. */
struct beginning {
    void(__cdecl *plain)(void *);       /* one of these two */
    unsigned(__stdcall *with_code)(void *);
    void *argument;
    HANDLE thread;                      /* _beginthread's: it closes it at its end */
};

static DWORD SYSTEM run(void *told) {
    const struct beginning is = *(struct beginning *)told;
    _sys_release(told);
    _sys_thread()->handle = is.thread;
    if (is.plain != 0) {
        (*is.plain)(is.argument);
        _endthread();
    }
    _endthreadex((*is.with_code)(is.argument));
    return 0;
}

static struct beginning *make(void *argument) {
    struct beginning *told = _sys_allocate(sizeof(struct beginning), 1);
    if (told != 0) told->argument = argument;
    else errno = ENOMEM;
    return told;
}

/* Null: errno says why. */
static HANDLE begin(struct beginning *told, SECURITY_ATTRIBUTES *security, unsigned stack, unsigned how, unsigned *number) {
    DWORD id;
    const HANDLE thread = CreateThread(security, stack, run, told, how, &id);
    if (thread == 0) {
        const int error = _win32_error();
        _sys_release(told);
        _lib_failed(error);
    } else if (number != 0) {
        *number = id;
    }
    return thread;
}

unsigned long __cdecl _beginthread(void(__cdecl *start)(void *), unsigned stack, void *argument) {
    struct beginning *told = make(argument);
    HANDLE thread;
    if (told == 0) return (unsigned long)-1;
    told->plain = start;
    thread = begin(told, 0, stack, WAITS, 0);
    if (thread == 0) return (unsigned long)-1;
    told->thread = thread;              /* (it does not run yet) */
    ResumeThread(thread);
    return (unsigned long)thread;
}

unsigned long __cdecl _beginthreadex(void *security, unsigned stack, unsigned(__stdcall *start)(void *), void *argument, unsigned how, unsigned *number) {
    struct beginning *told = make(argument);
    if (told == 0) return 0;
    told->with_code = start;
    return (unsigned long)begin(told, security, stack, how, number);
}

void __cdecl _endthread(void) {
    const HANDLE mine = _sys_thread()->handle;
    if (mine != 0) CloseHandle(mine);
    _endthreadex(0);
}

void __cdecl _endthreadex(unsigned code) {
    _sys_thread_ends();
    ExitThread(code);
}
