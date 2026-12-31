/* _sys_allocate _sys_resize _sys_release _sys_size_of _sys_check_heap _sys_shrink_heap _win32_end_heap _win32_heap: the heap, one of Windows' own */
#include "win32.h"

API HANDLE SYSTEM HeapCreate(DWORD options, DWORD first, DWORD most);
API void *SYSTEM HeapAlloc(HANDLE heap, DWORD options, DWORD size);
API void *SYSTEM HeapReAlloc(HANDLE heap, DWORD options, void *block, DWORD size);
API BOOL SYSTEM HeapFree(HANDLE heap, DWORD options, void *block);
API DWORD SYSTEM HeapSize(HANDLE heap, DWORD options, const void *block);
API BOOL SYSTEM HeapValidate(HANDLE heap, DWORD options, const void *block);
API DWORD SYSTEM HeapCompact(HANDLE heap, DWORD options);
API BOOL SYSTEM HeapDestroy(HANDLE heap);

#define ZEROED 0x08                     /* HEAP_ZERO_MEMORY */
#define IN_PLACE 0x10                   /* HEAP_REALLOC_IN_PLACE_ONLY */

/* The program's, apart from the one of the process. A DLL has one, too. */
HANDLE _win32_heap = 0;
static long lock;

void *__cdecl _sys_allocate(size_t size, int zeroed) {
    if (_win32_heap == 0) {
        _sys_lock(&lock);
        if (_win32_heap == 0) _win32_heap = HeapCreate(0, 4096, 0);
        _sys_unlock(&lock);
        if (_win32_heap == 0) return 0;
    }
    return HeapAlloc(_win32_heap, zeroed ? ZEROED : 0, size);
}

void *__cdecl _sys_resize(void *block, size_t size, int in_place) { return HeapReAlloc(_win32_heap, in_place ? IN_PLACE : 0, block, size); }
void __cdecl _sys_release(void *block) { HeapFree(_win32_heap, 0, block); }
size_t __cdecl _sys_size_of(void *block) { return HeapSize(_win32_heap, 0, block); }
int __cdecl _sys_check_heap(void) { return _win32_heap == 0 ? 1 : HeapValidate(_win32_heap, 0, 0) ? 0 : 2; }

void __cdecl _sys_shrink_heap(void) {
    if (_win32_heap != 0) HeapCompact(_win32_heap, 0);
}

void __cdecl _win32_end_heap(void) {
    if (_win32_heap != 0) HeapDestroy(_win32_heap);
    _win32_heap = 0;
}
