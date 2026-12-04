#ifndef GUIREV2_DMEM_H
#define GUIREV2_DMEM_H

/* REV3.11b: one CPU-cached DIRECT-memory block for everything large.
 *
 * WHY: the REV3.11 hardware run (2026-11-07 12:16) rendered at 2.9 FPS
 * because `PERF: shadow mmap FAILED` -- anonymous mmap (MAP_ANON|MAP_PRIVATE)
 * draws on the host title's FLEXIBLE memory, of which this host leaves
 * ~38 MiB (R2-F2 capacity plan). REV3.10-anim already lost its background
 * cache at that limit (`bgcache mmap FAILED` in its log); the 6.3 MB art
 * pack then pushed the shadow buffer over it too, so every blend hit the
 * uncached framebuffer. Direct memory has gigabytes free (R2-F1: ~3.2 GiB).
 *
 * This module allocates ONE block with sceKernelAllocateDirectMemory
 * (memory type 0 = write-back, CPU-cached) and maps it RW; a bump allocator
 * hands out 64-byte-aligned pieces. If any step fails, dmem_alloc() returns
 * 0 and callers fall back to the old mmap path (logged). Torn down in the
 * frozen runtime's proven order: munmap the VA, then release the physical
 * range. Same call shapes as platform.c (alignment 0x200000). */

#include "../../../../LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/core.h"

int   dmem_init(void *G, void *D, u64 bytes);      /* 1 on success */
void *dmem_alloc(u64 bytes);                       /* 0 when not initialised / exhausted */
u64   dmem_used(void);
u64   dmem_size(void);
u64   dmem_phys(void);
int   dmem_ready(void);
void  dmem_shutdown(void);

#endif
