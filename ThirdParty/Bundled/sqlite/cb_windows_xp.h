/* cb_windows_xp.h -- included before sqlite3.c in the 32-bit program, which runs on Windows XP: the functions this SQLite takes from
   later Windows, made of older ones. It uses each lock exclusively only, and the tick count only as one of its random numbers. */
#ifndef CB_WINDOWS_XP_H
#define CB_WINDOWS_XP_H

#include <windows.h>

static BOOLEAN cb_xp_try_lock(SRWLOCK* lock) {
    return InterlockedCompareExchangePointer(&lock->Ptr, (PVOID)1, NULL) == NULL;
}
static VOID cb_xp_lock(SRWLOCK* lock) {
    int tries = 0;
    while (!cb_xp_try_lock(lock)) Sleep(++tries < 64 ? 0 : 1);
}
static VOID cb_xp_unlock(SRWLOCK* lock) { InterlockedExchangePointer(&lock->Ptr, NULL); }
static VOID cb_xp_make_lock(SRWLOCK* lock) { lock->Ptr = NULL; }
static ULONGLONG WINAPI cb_xp_tick_count(VOID) { return GetTickCount(); }

#define TryAcquireSRWLockExclusive cb_xp_try_lock
#define AcquireSRWLockExclusive cb_xp_lock
#define ReleaseSRWLockExclusive cb_xp_unlock
#define InitializeSRWLock cb_xp_make_lock
#define GetTickCount64 cb_xp_tick_count

#endif
