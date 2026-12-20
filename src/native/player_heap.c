/* SPDX-License-Identifier: GPL-3.0-only
 * V7 native video path: the player's heap (heap_ps4.c), as large as the one NEXT4 had (2560 MiB), and readable by the
 * graphics processor: the decoder's pictures are in it. Outside "gd" heap_ps4.c does what PacBrew's libc does. */
#include "heap_ps4.h"

uint64_t v7_heap_direct_bytes = (uint64_t) 2560 << 20;
int v7_heap_for_gpu = 1;
