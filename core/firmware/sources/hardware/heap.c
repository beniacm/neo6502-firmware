// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      heap.c
//      Purpose :   A heap that only gives (NEO_SIMPLE_HEAP)
//
// ***************************************************************************************
// ***************************************************************************************
//
//      With string to number done without it (strtod.c), the firmware's only heap users
//      are at start: the DVI library's three line buffers (3 x 3840 bytes) and its four
//      queues (4 x 36 bytes). Nothing is given back. This heap hands out memory from the
//      end of .bss to the top of RAM, 8 byte aligned, with a 4 byte size before each block
//      (and 4 spare, for 8 byte alignment); free gives back only the last block. That saves the C library's
//      allocator and its 1 KB table, and its 4 KB steps.
//      Running out returns NULL; the SDK's malloc wrapper then stops the firmware with
//      "Out of memory" (PICO_MALLOC_PANIC), as before.
//
// ***************************************************************************************

#if NEO_SIMPLE_HEAP

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <reent.h>
#include "hardware/sync.h"

extern char __end__;                                                            // Linker: end of .bss
extern char __HeapLimit;                                                        // Linker: top of RAM

static char *heapNext = NULL;
static char *heapLast = NULL;                                                   // The last block given

static void *_HEAPGive(size_t size) {                                           // Block: 4 spare, 4 size, data
    uint32_t irq = save_and_disable_interrupts();
    if (heapNext == NULL) heapNext = (char *)(((uintptr_t)&__end__ + 7) & ~(uintptr_t)7);
    void *p = NULL;
    if (size < 0x40000) {
        size_t need = 8 + ((size + 7) & ~(size_t)7);
        if (need <= (size_t)(&__HeapLimit - heapNext)) {
            p = heapNext + 8;                                                   // (8 aligned)
            ((uint32_t *)p)[-1] = (uint32_t)size;
            heapLast = heapNext;
            heapNext += need;
        }
    }
    restore_interrupts(irq);
    return p;
}

void *malloc(size_t size) {
    return _HEAPGive(size);
}

void free(void *p) {
    if (p == NULL) return;
    uint32_t irq = save_and_disable_interrupts();
    if (heapLast != NULL && (char *)p == heapLast + 8) {                        // The last one: give it back
        heapNext = heapLast;heapLast = NULL;
    }
    restore_interrupts(irq);
}

void *calloc(size_t n,size_t size) {
    if (size != 0 && n > 0x40000 / size) return NULL;
    void *p = _HEAPGive(n * size);                                              // Not malloc: GCC makes
    if (p != NULL) memset(p,0,n * size);                                        // malloc + memset into a
                                                                                // call of calloc, itself
    return p;
}

void *realloc(void *old,size_t size) {
    if (old == NULL) return malloc(size);
    uint32_t had = *((uint32_t *)old - 1);
    if (size <= had) return old;
    void *p = malloc(size);
    if (p != NULL) { memcpy(p,old,had);free(old); }
    return p;
}

void *_malloc_r(struct _reent *r,size_t size) { (void)r;return malloc(size); }
void _free_r(struct _reent *r,void *p) { (void)r;free(p); }
void *_calloc_r(struct _reent *r,size_t n,size_t size) { (void)r;return calloc(n,size); }
void *_realloc_r(struct _reent *r,void *p,size_t size) { (void)r;return realloc(p,size); }

//
//      What is left (API 1,14): after start nothing more is taken.
//
size_t NEOHeapLeft(void) {
    if (heapNext == NULL) return (size_t)(&__HeapLimit - &__end__);
    return (size_t)(&__HeapLimit - heapNext);
}

#else
#include <stddef.h>
size_t NEOHeapLeft(void) { return 0xFFFF; }                                     // (not known with newlib's)
#endif

