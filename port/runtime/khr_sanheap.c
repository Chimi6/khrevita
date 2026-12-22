/* AddressSanitizer over the game's expanded heaps (checking builds only: KHR_SANITIZE=address,
 * docs/port/sanitize.md). Every NNS expanded heap keeps its free blocks and its 16-byte block headers
 * poisoned; an allocation unpoisons its own bytes and a free poisons them again, so a read or write
 * past a block, or into a freed one, is reported. The three entry points below replace the game's (the
 * port's definitions win at link time) and do what its C does; the heap's own C is compiled without the
 * sanitizer (CMakeLists.txt), as it works on the headers. The layout of the heaps does not change.
 *
 * Blocks are 4-aligned and the shadow has one byte for 8, so up to 4 bytes before a block that starts
 * mid-granule go unseen. */
#include <sanitizer/asan_interface.h>
#include <stdio.h>

#include "khr_runtime.h"

#define HEAD_SIZE 0x4cu /* NNSiFndHeapHead + NNSiFndExpHeapHead, and the least a first block needs */
#define BLOCK_HEAD 0x10u

int khr_sanheap_busy; /* the heap is clearing memory it is about to hand out (hal/mi_copy.c) */

extern void *AllocateExpandedHeapFromHead_02012e9c(void *heap, unsigned int size, int align);
extern void *AllocateExpandedHeapFromTail_02012f50(void *heap, unsigned int size, int align);
extern void *InitializeExpandedHeap_02012c80(void *start, void *end, unsigned short flags);
extern void DecodeMemoryBlockRegion_02012bd0(void **out, char *block);
extern void *RemoveFreeMemoryBlock_02012bfc(void *list, void *block);
extern int RecycleExpandedHeapRegion_02013000(void *exp_head, const void *region);

__attribute__((no_sanitize_address)) static unsigned int block_size(char *block)
{
    return *(unsigned int *)(block + 4);
}

void *CreateExpandedHeap_020130f0(void *start, unsigned int size, unsigned short flags)
{
    unsigned int lo = ((unsigned int)start + 3u) & ~3u, hi = ((unsigned int)start + size) & ~3u;
    void *heap;
    if (lo > hi || hi - lo < HEAD_SIZE)
        return 0;
    ASAN_UNPOISON_MEMORY_REGION((void *)lo, hi - lo);
    heap = InitializeExpandedHeap_02012c80((void *)lo, (void *)hi, flags);
    ASAN_POISON_MEMORY_REGION((char *)lo + 0x3c, hi - lo - 0x3c);
    return heap;
}

void *AllocateFromExpandedHeapEx_02013134(void *heap, unsigned int size, int align)
{
    char *p;
    if (size == 0)
        size = 1;
    size = (size + 3u) & ~3u;
    khr_sanheap_busy++;
    p = align >= 0 ? AllocateExpandedHeapFromHead_02012e9c(heap, size, align)
                   : AllocateExpandedHeapFromTail_02012f50(heap, size, -align);
    khr_sanheap_busy--;
    if (p) {
        ASAN_POISON_MEMORY_REGION(p - BLOCK_HEAD, BLOCK_HEAD);
        ASAN_UNPOISON_MEMORY_REGION(p, block_size(p - BLOCK_HEAD));
    }
    return p;
}

void FND_FreeExpandedHeapBlock_020132c4(void *heap, void *memory)
{
    char *exp_head = (char *)heap + 0x24, *block = (char *)memory - BLOCK_HEAD;
    void *region[2];
    unsigned int size = block_size(block);
    DecodeMemoryBlockRegion_02012bd0(region, block);
    RemoveFreeMemoryBlock_02012bfc(exp_head + 8, block);
    RecycleExpandedHeapRegion_02013000(exp_head, region);
    ASAN_POISON_MEMORY_REGION(memory, size);
}

/* An access checked by hand for the few port routines that are not instrumented. */
void khr_san_check(const volatile void *p, unsigned long size)
{
    char *bad = size ? __asan_region_is_poisoned((void *)p, size) : 0;
    if (bad)
        (void)*(volatile char *)bad;
}

/* Called by the sanitizer after each report. */
void __asan_on_error(void)
{
    unsigned long khr_frame_number(void);
    fprintf(stderr, "khrevita: ASan report at frame %lu\n", khr_frame_number());
}
