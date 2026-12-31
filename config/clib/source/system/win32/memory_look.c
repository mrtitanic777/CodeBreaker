/* _sys_next_block _sys_fill_heap _heapused: the heap, looked at */
#include <malloc.h>
#include <string.h>
#include "win32.h"

struct entry {                          /* PROCESS_HEAP_ENTRY */
    void *lpData;
    DWORD cbData;
    unsigned char cbOverhead, iRegionIndex;
    unsigned short wFlags;
    DWORD rest[4];                      /* of a region: the bytes with memory, those without, and two places */
};
API BOOL SYSTEM HeapWalk(HANDLE heap, struct entry *entry);

#define IS_REGION 1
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

size_t __cdecl _heapused(size_t *used, size_t *committed) {
    struct entry entry;
    size_t in_blocks = 0, with_memory = 0, all = 0;
    memset(&entry, 0, sizeof(entry));
    while (_win32_heap != 0 && HeapWalk(_win32_heap, &entry)) {
        if (entry.wFlags & IS_REGION) {
            with_memory += entry.rest[0];
            all += entry.rest[0] + entry.rest[1];
        } else if (entry.wFlags & IS_USED) in_blocks += entry.cbData + entry.cbOverhead;
    }
    /* (a large block may lie outside of all regions) */
    if (with_memory < in_blocks) with_memory = in_blocks;
    if (used != 0) *used = in_blocks;
    if (committed != 0) *committed = with_memory;
    return all < with_memory ? with_memory : all;
}
