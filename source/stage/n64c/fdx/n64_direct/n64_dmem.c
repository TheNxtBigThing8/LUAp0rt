/* N64 CONSOLE (EXPERIMENTAL, Claude 2026-11-27) -- one CPU-cached DIRECT-memory block for the N64 core's heap.
 * A copy of the frontend's hardware-proven module (native/apps/guirev2/dmem.c, REV3.11b; direct-memory lifecycle
 * R2-F1 HW PASS: 4.5 GiB pool, ~3.2 GiB largest free run on FW 7.61) with two changes:
 *   - it does not log: it runs BEFORE shim_init (the heap it maps is the shim's arena), so the status is kept as a
 *     code + numbers and main.c prints it once the logger is up;
 *   - symbols come through the runtime's SYM() (core.h) instead of the frontend's resolve_sym().
 * Same call shapes as platform.c (alignment 0x200000, type 0 = write-back, CPU read|write); torn down in the proven
 * order: munmap the VA, then release the physical range. */
#include "core.h"
#include "n64_dmem.h"

#define N64D_ALIGN 0x200000ull
#define N64D_TYPE  0
#define N64D_PROT  0x3

static struct { void *G, *munmap, *release; u64 phys, size; u8 *base; int ready; s32 rc; u64 total; } M;

int n64_dmem_init(void *G, void *D, u64 bytes)
{
    void *alloc = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelAllocateDirectMemory");
    void *map   = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelMapDirectMemory");
    void *dsize = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelGetDirectMemorySize");
    u64 len = (bytes + N64D_ALIGN - 1) & ~(N64D_ALIGN - 1), phys = 0;
    void *va = 0;
    M.G = G; M.ready = 0; M.rc = 0;
    M.munmap  = SYM(G, D, LIBKERNEL_HANDLE, "munmap");
    M.release = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelReleaseDirectMemory");
    if (!alloc || !map || !M.munmap || !M.release) { M.rc = -1; return 0; }
    M.total = dsize ? NC(G, dsize, 0, 0, 0, 0, 0, 0) : 0x300000000ull;
    M.rc = (s32)NC(G, alloc, 0, M.total, len, N64D_ALIGN, N64D_TYPE, (u64)&phys);
    if (M.rc != 0 || !phys) { if (!M.rc) M.rc = -2; return 0; }
    M.rc = (s32)NC(G, map, (u64)&va, len, N64D_PROT, 0, phys, N64D_ALIGN);
    if (M.rc != 0 || !va) { NC(G, M.release, phys, len, 0, 0, 0, 0); if (!M.rc) M.rc = -3; return 0; }
    M.phys = phys; M.size = len; M.base = (u8 *)va; M.ready = 1;
    return 1;
}

void *n64_dmem_base(void) { return M.ready ? M.base : 0; }
u64   n64_dmem_size(void) { return M.ready ? M.size : 0; }
u64   n64_dmem_phys(void) { return M.phys; }
u64   n64_dmem_total(void) { return M.total; }
s32   n64_dmem_rc(void)   { return M.rc; }

/* returns 1 when both the unmap and the release succeeded; *mr / *rr get the two return codes */
int n64_dmem_shutdown(s32 *mr, s32 *rr)
{
    s32 a = 0, b = 0;
    if (!M.ready) return 0;
    a = (s32)NC(M.G, M.munmap, (u64)M.base, M.size, 0, 0, 0, 0);
    b = (s32)NC(M.G, M.release, M.phys, M.size, 0, 0, 0, 0);
    if (mr) *mr = a;
    if (rr) *rr = b;
    M.ready = 0; M.base = 0;
    return a == 0 && b == 0;
}
