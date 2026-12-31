/* _sys_widen _sys_narrow: from narrow characters to wide ones and back, by the computer's code page */
#include "../../system/win32/win32.h"

API int SYSTEM MultiByteToWideChar(unsigned page, DWORD how, const char *from, int length, wchar_t *to, int size);
API int SYSTEM WideCharToMultiByte(unsigned page, DWORD how, const wchar_t *from, int length, char *to, int size, const char *unknown, BOOL *was_unknown);

/* (page 0 is the computer's; the length -1 goes to the 0, which is counted) */
size_t __cdecl _sys_widen(const char *from, wchar_t *to, size_t size) { return (size_t)MultiByteToWideChar(0, 0, from, -1, to, (int)size); }
size_t __cdecl _sys_narrow(const wchar_t *from, char *to, size_t size) { return (size_t)WideCharToMultiByte(0, 0, from, -1, to, (int)size, 0, 0); }
