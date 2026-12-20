/* SPDX-License-Identifier: GPL-3.0-only
 * The C / C++ heap for a V7 program in the package category "gd" (4608 MiB of direct memory).
 *
 * Why: PacBrew's libc (malloc.lo) maps 2560 MiB of *system* flexible memory in the first malloc
 * (sceKernelMapNamedSystemFlexibleMemory, 0xa0000000 bytes). A "gde" process may do that; a "gd" process has its own
 * flexible budget (442 MiB measured, VLAB00004) and the heap stays NULL: the process dies in its first allocation.
 * That is where every gd program of NEXT3, NEXT4 and NATIVE1 ended (docs/v7-native/NATIVE1-CONSOLE-RESULTS.md).
 *
 * This object defines every symbol of malloc.lo, so the linker never takes that one. Same allocator behind it
 * (libSceLibcInternal's mspace, what V7 Player has always run on), other memory under it:
 *   gd  (more than 1 GiB of direct memory): v7_heap_direct_bytes of direct memory (write-back, 2 MiB pages);
 *       when that fails: a smaller flexible mapping (256 to 16 MiB); when that fails: a small static block (enough to write a log)
 *   gde: exactly what malloc.lo does
 * v7_heap_state says which one it was, with every return code, for the program's log.
 */
#include "heap_ps4.h"

#include <errno.h>
#include <stdatomic.h>
#include <string.h>
#include <sys/types.h>

int32_t sceKernelReserveVirtualRange(void **address, size_t bytes, int flags, size_t alignment);
int32_t sceKernelMapNamedSystemFlexibleMemory(void **address, size_t bytes, int prot, int flags, const char *name);
int32_t sceKernelAllocateDirectMemory(off_t from, off_t to, size_t bytes, size_t alignment, int type, off_t *at);
int32_t sceKernelMapDirectMemory(void **address, size_t bytes, int prot, int flags, off_t at, size_t alignment);
int32_t sceKernelReleaseDirectMemory(off_t at, size_t bytes);
size_t sceKernelGetDirectMemorySize(void);
void *sceLibcMspaceCreate(const char *name, void *base, size_t bytes, unsigned flags);
void *sceLibcMspaceMalloc(void *space, size_t bytes);
void *sceLibcMspaceCalloc(void *space, size_t count, size_t bytes);
void *sceLibcMspaceRealloc(void *space, void *p, size_t bytes);
void *sceLibcMspaceMemalign(void *space, size_t alignment, size_t bytes);
int sceLibcMspaceFree(void *space, void *p);

#define MIB ((size_t) 1 << 20)
enum { PROT_RW = 3, PROT_RW_GPU = 0x33, MAP_AT = 0x10, WB_ONION = 0, SMALL_BYTES = 4 << 20 };

/* not const: the compiler would use this value here even when the program defines its own */
__attribute__((weak)) uint64_t v7_heap_direct_bytes = 512 * MIB;

__attribute__((weak)) int v7_heap_for_gpu = 0;

struct V7HeapState v7_heap_state;
int __malloc_replaced = 0;   /* malloc.lo's; read by musl's dynamic linker part only */

static void *space;
static atomic_flag starting = ATOMIC_FLAG_INIT;
static atomic_int ready;
static _Alignas(16384) unsigned char small[SMALL_BYTES];
static atomic_size_t smallUsed;

static int adopt(void *base, size_t bytes, uint32_t source) {
    space = sceLibcMspaceCreate("v7 heap", base, bytes, 0);
    v7_heap_state.space = space;
    if (space == NULL) {
        v7_heap_state.refused |= 1u << source;
        return 0;
    }
    v7_heap_state.source = source;
    v7_heap_state.base = base;
    v7_heap_state.bytes = bytes;
    return 1;
}

static int systemFlexible(void) {   /* malloc.lo, call for call */
    const size_t bytes = 0xa0000000;
    void *base = NULL;
    v7_heap_state.rcReserve = sceKernelReserveVirtualRange(&base, bytes, 0, 0x4000);
    if (v7_heap_state.rcReserve < 0) {
        return 0;
    }
    v7_heap_state.rcSystemFlexible = sceKernelMapNamedSystemFlexibleMemory(&base, bytes, 2, MAP_AT, "SceLibcHeap");
    return v7_heap_state.rcSystemFlexible >= 0 && adopt(base, bytes, V7_HEAP_SYSTEM_FLEXIBLE);
}

static int direct(void) {
    for (size_t bytes = (size_t) v7_heap_direct_bytes & ~(2 * MIB - 1); bytes >= 64 * MIB; bytes = (bytes / 2) & ~(2 * MIB - 1)) {
        off_t at = -1;
        v7_heap_state.rcAllocate = sceKernelAllocateDirectMemory(0, (off_t) v7_heap_state.directTotal, bytes, 2 * MIB,
                                                                 WB_ONION, &at);
        if (v7_heap_state.rcAllocate != 0) {
            continue;
        }
        void *base = NULL;
        if (v7_heap_for_gpu) {
            v7_heap_state.rcMapGpu = sceKernelMapDirectMemory(&base, bytes, PROT_RW_GPU, 0, at, 2 * MIB);
            v7_heap_state.gpuVisible = v7_heap_state.rcMapGpu == 0 && base != NULL;
        }
        if (!v7_heap_state.gpuVisible) {
            base = NULL;
            v7_heap_state.rcMap = sceKernelMapDirectMemory(&base, bytes, PROT_RW, 0, at, 2 * MIB);
        }
        if (v7_heap_state.rcMap == 0 && base != NULL && adopt(base, bytes, V7_HEAP_DIRECT)) {
            return 1;
        }
        if (v7_heap_state.rcMap != 0) {
            sceKernelReleaseDirectMemory(at, bytes);
        }
        return 0;
    }
    return 0;
}

static int flexible(void) {
    for (size_t bytes = 256 * MIB; bytes >= 16 * MIB; bytes /= 2) {
        void *base = NULL;
        v7_heap_state.rcFlexible = sceKernelMapNamedSystemFlexibleMemory(&base, bytes, PROT_RW, 0, "SceLibcHeap");
        if (v7_heap_state.rcFlexible == 0 && base != NULL) {
            return adopt(base, bytes, V7_HEAP_FLEXIBLE);
        }
    }
    return 0;
}

int malloc_init(void) {
    if (atomic_load_explicit(&ready, memory_order_acquire)) {
        return 0;
    }
    while (atomic_flag_test_and_set_explicit(&starting, memory_order_acquire)) {
    }
    if (!atomic_load_explicit(&ready, memory_order_relaxed)) {
        v7_heap_state.directTotal = sceKernelGetDirectMemorySize();
        const int game = v7_heap_state.directTotal > 1024 * MIB;
        if (!(game ? direct() || flexible() : systemFlexible() || flexible())) {
            v7_heap_state.source = V7_HEAP_SMALL;
            v7_heap_state.base = small;
            v7_heap_state.bytes = SMALL_BYTES;
        }
        atomic_store_explicit(&ready, 1, memory_order_release);
    }
    atomic_flag_clear_explicit(&starting, memory_order_release);
    return 0;
}

int malloc_finalize(void) { return 0; }   /* the system takes the memory back with the process */

/* the static block: a counter; every block carries its size in front of it; nothing is given back */
static void *smallTake(size_t alignment, size_t bytes) {
    if (alignment < 16) {
        alignment = 16;
    }
    if (bytes > SMALL_BYTES || alignment > 16384) {
        errno = ENOMEM;
        return NULL;
    }
    const size_t from = atomic_fetch_add(&smallUsed, bytes + alignment + 32);
    if (from + bytes + alignment + 32 > SMALL_BYTES) {
        errno = ENOMEM;
        return NULL;
    }
    unsigned char *p = (unsigned char *) (((uintptr_t) small + from + 16 + alignment - 1) & ~(uintptr_t) (alignment - 1));
    memcpy(p - sizeof(size_t), &bytes, sizeof(size_t));
    return p;
}

static int isSmall(const void *p) { return (const unsigned char *) p >= small && (const unsigned char *) p < small + SMALL_BYTES; }

static void *checked(void *p) {
    if (p == NULL) {
        errno = ENOMEM;
    }
    return p;
}

void *malloc(size_t bytes) {
    malloc_init();
    return space ? checked(sceLibcMspaceMalloc(space, bytes)) : smallTake(16, bytes);
}

void free(void *p) {
    if (p != NULL && space != NULL && !isSmall(p)) {
        sceLibcMspaceFree(space, p);
    }
}

void *calloc(size_t count, size_t bytes) {
    size_t all;
    if (__builtin_mul_overflow(count, bytes, &all)) {
        errno = ENOMEM;
        return NULL;
    }
    malloc_init();
    return space ? checked(sceLibcMspaceCalloc(space, count, bytes)) : smallTake(16, all);   /* never reused: zero */
}

void *realloc(void *p, size_t bytes) {
    malloc_init();
    if (space != NULL) {
        return checked(sceLibcMspaceRealloc(space, p, bytes));
    }
    void *q = smallTake(16, bytes);
    if (p != NULL && q != NULL) {
        size_t had;
        memcpy(&had, (unsigned char *) p - sizeof(size_t), sizeof(size_t));
        memcpy(q, p, had < bytes ? had : bytes);
    }
    return q;
}

void *__memalign(size_t alignment, size_t bytes) {
    malloc_init();
    return space ? checked(sceLibcMspaceMemalign(space, alignment, bytes)) : smallTake(alignment, bytes);
}

__attribute__((weak, alias("__memalign"))) void *memalign(size_t alignment, size_t bytes);
