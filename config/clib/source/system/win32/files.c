/* _sys_close _sys_read _sys_write _sys_seek _sys_cut _sys_flush _sys_duplicate _sys_lock_part _sys_standard _sys_make_standard _sys_kind: open files */
#include "win32.h"

API BOOL SYSTEM CloseHandle(HANDLE handle);
API BOOL SYSTEM ReadFile(HANDLE file, void *to, DWORD count, DWORD *read, void *overlapped);
API BOOL SYSTEM WriteFile(HANDLE file, const void *from, DWORD count, DWORD *written, void *overlapped);
API DWORD SYSTEM SetFilePointer(HANDLE file, long distance, long *high, DWORD from);
API BOOL SYSTEM SetEndOfFile(HANDLE file);
API BOOL SYSTEM FlushFileBuffers(HANDLE file);
API HANDLE SYSTEM GetCurrentProcess(void);
API BOOL SYSTEM DuplicateHandle(HANDLE from, HANDLE handle, HANDLE to, HANDLE *second, DWORD access, BOOL inherit, DWORD options);
API BOOL SYSTEM LockFile(HANDLE file, DWORD low, DWORD high, DWORD length, DWORD length_high);
API BOOL SYSTEM UnlockFile(HANDLE file, DWORD low, DWORD high, DWORD length, DWORD length_high);
API HANDLE SYSTEM GetStdHandle(DWORD which);
API DWORD SYSTEM GetFileType(HANDLE file);
API DWORD SYSTEM GetLastError(void);
API void SYSTEM SetLastError(DWORD error);

int __cdecl _sys_close(long handle) { return RESULT(CloseHandle((HANDLE)handle)); }

int __cdecl _sys_read(long handle, void *to, size_t count, size_t *done) {
    DWORD read = 0;
    int error = RESULT(ReadFile((HANDLE)handle, to, count, &read, 0));
    if (error == 109) error = 0;                            /* ERROR_BROKEN_PIPE: the writer is gone, which is the end */
    *done = read;
    return error;
}

int __cdecl _sys_write(long handle, const void *from, size_t count, size_t *done) {
    DWORD written = 0;
    const int error = RESULT(WriteFile((HANDLE)handle, from, count, &written, 0));
    *done = written;
    return error == 112 ? 0 : error;                        /* ERROR_DISK_FULL */
}

/* (0xffffffff is a place as well as the word for an error) */
int __cdecl _sys_seek(long handle, long distance, int from, long *place) {
    DWORD at;
    SetLastError(0);
    at = SetFilePointer((HANDLE)handle, distance, 0, (DWORD)from);
    if (at == 0xffffffffUL && GetLastError() != 0) return _win32_error();
    *place = (long)at;
    return 0;
}

int __cdecl _sys_cut(long handle) { return RESULT(SetEndOfFile((HANDLE)handle)); }
int __cdecl _sys_flush(long handle) { return RESULT(FlushFileBuffers((HANDLE)handle)); }

int __cdecl _sys_duplicate(long handle, long *second) {
    HANDLE made;
    if (!DuplicateHandle(GetCurrentProcess(), (HANDLE)handle, GetCurrentProcess(), &made, 0, 1, 2)) return _win32_error();     /* DUPLICATE_SAME_ACCESS */
    *second = (long)made;
    return 0;
}

int __cdecl _sys_lock_part(long handle, long place, long length, int locked) {
    return RESULT(locked ? LockFile((HANDLE)handle, (DWORD)place, 0, (DWORD)length, 0) : UnlockFile((HANDLE)handle, (DWORD)place, 0, (DWORD)length, 0));
}

long __cdecl _sys_standard(int number) {
    const HANDLE handle = number > 2 ? 0 : GetStdHandle((DWORD)-10 - (DWORD)number);
    return handle == 0 || handle == NO_HANDLE ? -1 : (long)handle;
}

API BOOL SYSTEM SetStdHandle(DWORD which, HANDLE handle);
void __cdecl _sys_make_standard(int number, long handle) { SetStdHandle((DWORD)(-10 - number), (HANDLE)handle); }

int __cdecl _sys_kind(long handle) {
    const DWORD type = GetFileType((HANDLE)handle) & 0xf;
    return type == 2 ? SYS_DEVICE : type == 3 ? SYS_PIPE : SYS_DISK;
}
