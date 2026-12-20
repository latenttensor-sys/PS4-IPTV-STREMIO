/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef V7_NATIVE_HEAP_PS4_H
#define V7_NATIVE_HEAP_PS4_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { V7_HEAP_NONE, V7_HEAP_SYSTEM_FLEXIBLE, V7_HEAP_DIRECT, V7_HEAP_FLEXIBLE, V7_HEAP_SMALL };

struct V7HeapState {
    uint32_t source;                   /* V7_HEAP_*; NONE: nothing allocated yet */
    uint32_t refused;                  /* bit per source: the memory was mapped, the allocator refused it */
    int32_t rcReserve, rcSystemFlexible, rcAllocate, rcMap, rcFlexible;   /* 0 also when not tried */
    uint64_t directTotal, bytes;
    void *base, *space;
    uint32_t gpuVisible;               /* the graphics processor can read the heap where it is */
    int32_t rcMapGpu;                  /* 0 also when not asked for */
};

extern struct V7HeapState v7_heap_state;

/* not 0: the heap is mapped for the graphics processor too (a program may define its own value); when the system refuses
 * that, for the processor alone (gpuVisible 0) */
extern int v7_heap_for_gpu;

/* how much direct memory the heap takes under gd; a program may define its own (strong) value */
extern uint64_t v7_heap_direct_bytes;

int malloc_init(void);                 /* also done by the first allocation */

#ifdef __cplusplus
}
#endif

#endif
