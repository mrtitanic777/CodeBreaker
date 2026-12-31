/* _heap_segment _heap_resize_segment _heap_release_segment _heap_huge: Windows' memory */
#include "win16.h"
#include "../int21/blocks.h"

unsigned __far __pascal GlobalAlloc(unsigned flags, unsigned long size);
unsigned __far __pascal GlobalReAlloc(unsigned handle, unsigned long size, unsigned flags);
unsigned __far __pascal GlobalFree(unsigned handle);
void __far *__far __pascal GlobalLock(unsigned handle);
API GlobalUnlock(unsigned handle);
unsigned long __far __pascal GlobalHandle(unsigned segment);
#define MAY_MOVE 0x0002                 /* (in protected mode the segment's number stays) */
#ifdef _LIB_DLL
#define OWNER 0x2000                    /* (the library's, not the program's that calls it: it stays when that one ends) */
#else
#define OWNER 0
#endif
#define ZEROED 0x0040
#define HANDLE_OF(segment) ((unsigned)GlobalHandle(segment))

unsigned __cdecl _heap_segment(unsigned size) {
    const unsigned handle = GlobalAlloc(MAY_MOVE | OWNER, size);
    return handle == 0 ? 0 : SEGMENT_OF(GlobalLock(handle));
}

int __cdecl _heap_resize_segment(unsigned segment, unsigned size) {
    const unsigned handle = HANDLE_OF(segment);
    if (GlobalReAlloc(handle, size, MAY_MOVE | OWNER) == 0) return 0;
    if (SEGMENT_OF(GlobalLock(handle)) == segment) {
        GlobalUnlock(handle);           /* (it was locked before) */
        return 1;
    }
    return 0;
}

void __cdecl _heap_release_segment(unsigned segment) {
    const unsigned handle = HANDLE_OF(segment);
    GlobalUnlock(handle);
    GlobalFree(handle);
}

unsigned __cdecl _heap_huge(unsigned long size) {
    const unsigned handle = GlobalAlloc(MAY_MOVE | ZEROED | OWNER, size);
    return handle == 0 ? 0 : SEGMENT_OF(GlobalLock(handle));
}
