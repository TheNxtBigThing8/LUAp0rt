/* luaport_flex.h -- G5 (REV3.16g5): byte-exact flexible-memory probes at
 * lifecycle boundaries, shared by every LUAp0rt image.
 *
 * The G4 hardware run (2026-11-09 18:58) showed the process's flexible pool
 * falling 38 MiB -> 0 across six launch cycles while every per-image counter
 * the images already kept (arena, direct memory, audio port) was balanced.
 * The shell's MiB-rounded probe could place the loss only "between images".
 * These helpers give every image the same byte-exact reading at ENTRY, after
 * INIT, before TEARDOWN and at RETURN, so the next log attributes every byte
 * to one window of one image (or to the shell between them).
 *
 * Pure functions over the caller's gadget and the already-resolved
 * sceKernelAvailableFlexibleMemorySize; no state, no allocation, never called
 * from a per-frame path. A failed call reads as -1 and is printed as such --
 * never as a plausible number.
 */
#ifndef LUAPORT_FLEX_H
#define LUAPORT_FLEX_H

#include "core.h"   /* u64 / s64 and NC (native_call through the eboot gadget) */

/* Available flexible memory in bytes, or -1 when the symbol is missing or the
   call fails. `fn` is SYM(G, D, LIBKERNEL_HANDLE, "sceKernelAvailableFlexibleMemorySize"). */
static inline s64 lpf_avail(void *G, void *fn)
{
    u64 v = 0;
    s64 rc;
    if (!fn) return -1;
    rc = (s64)NC(G, fn, (u64)&v, 0, 0, 0, 0, 0);
    return (rc == 0) ? (s64)v : -1;
}

/* Signed difference "now - ref", or 0 when either reading failed (so a failed
   probe never masquerades as a gain or a loss). */
static inline s64 lpf_delta(s64 now, s64 ref)
{
    return (now < 0 || ref < 0) ? 0 : (now - ref);
}

#endif /* LUAPORT_FLEX_H */
