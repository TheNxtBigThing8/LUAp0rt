/* REV3.11b direct-memory block. See dmem.h. SPDX: original work. */
#include "dmem.h"
#include "../../../../LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/platform.h"
#include <stdio.h>

#define DMEM_ALIGN   0x200000ull          /* 2 MiB, as platform.c */
#define DMEM_TYPE    0                    /* write-back (CPU-cached) */
#define DMEM_PROT    0x3                  /* CPU read | write */

static struct {
    void *G, *munmap, *release;
    u64   phys, size, used;
    u8   *base;
    int   ready;
} M;

int dmem_init(void *G, void *D, u64 bytes) {
    M.ready = 0; M.base = 0; M.phys = 0; M.used = 0; M.G = G;
    void *alloc = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelAllocateDirectMemory");
    void *map   = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelMapDirectMemory");
    void *dsize = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelGetDirectMemorySize");
    M.munmap  = resolve_sym(G, D, LIBKERNEL_HANDLE, "munmap");
    M.release = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelReleaseDirectMemory");
    if (!alloc || !map || !M.munmap || !M.release) { printf("DMEM: symbols unresolved -- flexible mmap fallback\n"); return 0; }
    u64 len = (bytes + DMEM_ALIGN - 1) & ~(DMEM_ALIGN - 1);
    u64 total = dsize ? NC(G, dsize, 0, 0, 0, 0, 0, 0) : 0x300000000ull;
    u64 phys = 0;
    s32 rc = (s32)NC(G, alloc, 0, total, len, DMEM_ALIGN, DMEM_TYPE, (u64)&phys);
    if (rc != 0 || !phys) { printf("DMEM: AllocateDirectMemory(%lu bytes, type %d) -> 0x%08x phys 0x%lx -- flexible mmap fallback\n", (unsigned long)len, DMEM_TYPE, (unsigned)rc, (unsigned long)phys); return 0; }
    void *va = 0;
    rc = (s32)NC(G, map, (u64)&va, len, DMEM_PROT, 0, phys, DMEM_ALIGN);
    if (rc != 0 || !va) {
        printf("DMEM: MapDirectMemory -> 0x%08x va %p -- releasing, flexible mmap fallback\n", (unsigned)rc, va);
        NC(G, M.release, phys, len, 0, 0, 0, 0);
        return 0;
    }
    M.phys = phys; M.size = len; M.base = (u8 *)va; M.ready = 1;
    printf("DMEM: direct memory block OK: %lu bytes at %p (phys 0x%lx, type %d, prot 0x%x, direct total 0x%lx)\n",
           (unsigned long)len, va, (unsigned long)phys, DMEM_TYPE, DMEM_PROT, (unsigned long)total);
    return 1;
}

void *dmem_alloc(u64 bytes) {
    if (!M.ready) return 0;
    u64 off = (M.used + 63) & ~63ull;
    if (off + bytes > M.size) { printf("DMEM: exhausted (%lu used of %lu, want %lu)\n", (unsigned long)M.used, (unsigned long)M.size, (unsigned long)bytes); return 0; }
    M.used = off + bytes;
    return M.base + off;
}
u64 dmem_used(void)  { return M.used; }
u64 dmem_size(void)  { return M.size; }
u64 dmem_phys(void)  { return M.phys; }
int dmem_ready(void) { return M.ready; }

void dmem_shutdown(void) {
    if (!M.ready) return;
    s32 mr = (s32)NC(M.G, M.munmap, (u64)M.base, M.size, 0, 0, 0, 0);
    s32 rr = (s32)NC(M.G, M.release, M.phys, M.size, 0, 0, 0, 0);
    printf("DMEM: VA unmapped -> %d, physical released (phys 0x%lx, %lu bytes) -> %d\n", (int)mr, (unsigned long)M.phys, (unsigned long)M.size, (int)rr);
    M.ready = 0; M.base = 0; M.phys = 0; M.used = 0;
}
