/* _sys_thread _sys_thread_ends _sys_lock _sys_unlock _sys_sleep _win32_end_threads _win32_be_alone: threads */
#include <stdlib.h>
#include "win32.h"

API DWORD SYSTEM GetLastError(void);
API void SYSTEM SetLastError(DWORD error);
API DWORD SYSTEM TlsAlloc(void);
API void *SYSTEM TlsGetValue(DWORD slot);
API BOOL SYSTEM TlsSetValue(DWORD slot, void *value);
API BOOL SYSTEM TlsFree(DWORD slot);
API DWORD SYSTEM GetCurrentThreadId(void);
API long SYSTEM InterlockedExchange(long *place, long value);
API void SYSTEM Sleep(DWORD milliseconds);

#define NO_SLOT 0xffffffffUL
static DWORD first_thread, slot = NO_SLOT;

static void prepare(void) {
    first_thread = GetCurrentThreadId();
    slot = TlsAlloc();
}
#pragma data_seg(".CRT$XIB")
static function prepares = prepare;
#pragma data_seg()

/* (this is asked for errno after a function of Windows failed, so that function's error has to stay) */
struct thread *__cdecl _sys_thread(void) {
    struct thread *mine;
    DWORD error;
    if (slot == NO_SLOT || GetCurrentThreadId() == first_thread) return &_lib_first_thread;
    error = GetLastError();
    mine = TlsGetValue(slot);
    if (mine == 0) {
        mine = _sys_allocate(sizeof(struct thread), 1);
        if (mine == 0) mine = &_lib_first_thread;
        else TlsSetValue(slot, mine);
    }
    SetLastError(error);
    return mine;
}

void __cdecl _sys_thread_ends(void) {
    struct thread *mine;
    if (slot == NO_SLOT || GetCurrentThreadId() == first_thread) return;
    mine = TlsGetValue(slot);
    if (mine == 0) return;
    TlsSetValue(slot, 0);
    _sys_release(mine);
}

static int alone;
void __cdecl _win32_be_alone(void) { alone = 1; }

void __cdecl _sys_lock(long *lock) {
    int times = 0;
    while (InterlockedExchange(lock, 1) != 0 && !alone) Sleep(++times < 50 ? 0 : 1);      /* (it may take long: the other one waits for a key) */
}

void __cdecl _sys_unlock(long *lock) { InterlockedExchange(lock, 0); }
void __cdecl _sys_sleep(unsigned long milliseconds) { Sleep(milliseconds); }

void __cdecl _win32_end_threads(void) {
    if (slot != NO_SLOT) TlsFree(slot);
    slot = NO_SLOT;
}
