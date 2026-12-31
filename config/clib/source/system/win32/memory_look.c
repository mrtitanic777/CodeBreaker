/* _sys_next_block _sys_fill_heap: the heap, looked at */
#include <string.h>
#include "win32.h"

struct entry {                          /* PROCESS_HEAP_ENTRY */
    void *lpData;
    DWORD cbData;
    unsigned char cbOverhead, iRegionIndex;
    unsigned short wFlags;
    DWORD rest[4];
};
API BOOL SYSTEM HeapWalk(HANDLE heap, struct entry *entry);

#define NO_BLOCK 3                      /* PROCESS_HEAP_REGION, PROCESS_HEAP_UNCOMMITTED_RANGE */
#define IS_USED 4                       /* PROCESS_HEAP_ENTRY_BUSY */

/* Windows goes on from its last answer. */
int __cdecl _sys_next_block(void *after, struct sys_block *block) {
    static struct entry entry;
    if (after == 0 || entry.lpData != after) {
        memset(&entry, 0, sizeof(entry));
        while (after != 0 && entry.lpData != after)
            if (!HeapWalk(_win32_heap, &entry)) return 0;
    }
    do
        if (!HeapWalk(_win32_heap, &entry)) return 0;
    while (entry.wFlags & NO_BLOCK);
    block->at = entry.lpData;
    block->size = entry.cbData;
    block->is_used = (entry.wFlags & IS_USED) != 0;
    return 1;
}

/* (Windows keeps notes of its own in what is free) */
void __cdecl _sys_fill_heap(char value) { (void)value; }
