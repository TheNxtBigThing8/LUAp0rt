/* LUAp0rt UNIVERSAL ROM-FINGERPRINT PROBE — Phase 3D0.5.
 *
 * READ-ONLY. See rom_fnv_probe.h for the full safety contract. The only
 * syscalls this translation unit resolves are sceKernelOpen, sceKernelRead,
 * sceKernelLseek, sceKernelClose. NEVER opens a file for write; NEVER
 * renames; NEVER unlinks; NEVER mkdirs; NEVER mounts. Every open uses
 * O_RDONLY (BSD flag 0). Deterministic: two invocations on the same file
 * with the same contract produce byte-identical results.
 */

#include "rom_fnv_probe.h"

#ifndef LUAPORT_SAVE_HOSTED
#  include "../../../../LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/platform.h"
#endif

/* BSD-style open flags + whence constants, identical to those save_storage
 * and rom_storage use. */
#define LPROM_O_RDONLY  0x0000
#define LPROM_SEEK_SET  0
#define LPROM_SEEK_END  2

typedef struct { void *open, *read, *seek, *close; int ready; } lprom_api_t;
static lprom_api_t LPA;

static int lprom_api_ensure(void *G, void *D)
{
    if (LPA.ready) return 1;
    LPA.open  = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelOpen");
    LPA.read  = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelRead");
    LPA.seek  = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelLseek");
    LPA.close = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelClose");
    LPA.ready = (LPA.open && LPA.read && LPA.seek && LPA.close) ? 1 : 0;
    return LPA.ready;
}

/* Pure FNV-1a 32 using contract-supplied constants. */
static u32 lprom_fnv_bytes(u32 h, u32 prime, const unsigned char *p, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++) {
        h ^= (u32)p[i];
        h *= prime;
    }
    return h;
}

/* Padding feed: hash `n` repetitions of `pad_byte`. */
static u32 lprom_fnv_pad(u32 h, u32 prime, u8 pad_byte, u32 n)
{
    u32 i;
    for (i = 0; i < n; i++) {
        h ^= (u32)pad_byte;
        h *= prime;
    }
    return h;
}

int luaport_rom_fnv_probe_contract_is_valid(
    const luaport_rom_fnv_probe_contract_t *c, u32 scratch_bytes)
{
    if (!c) return 0;
    if (c->fnv_prime == 0u) return 0;
    if (c->max_file_bytes == 0u) return 0;
    if (c->read_chunk_size == 0u) return 0;
    if (scratch_bytes < LUAPORT_ROM_FNV_PROBE_SCRATCH_MIN) return 0;
    /* round_boundary_bytes 0 is valid (no rounding).
     * cap_bytes 0 is valid (no cap).
     * Non-power-of-two round boundaries are allowed to keep the contract
     * system-neutral; GBA uses 32768 (power of two) but another consumer
     * might not. We only insist round_boundary > 0 when used. */
    return 1;
}

u32 luaport_rom_fnv_probe_plan_bytes(u32 file_size,
    const luaport_rom_fnv_probe_contract_t *c)
{
    u32 n;
    if (!c) return 0u;
    n = file_size;
    if (c->round_boundary_bytes) {
        u32 b = c->round_boundary_bytes;
        /* Round-up without triggering u32 overflow for extreme file_size. */
        if (n > (0xFFFFFFFFu - (b - 1u))) return 0u;
        n = ((n + (b - 1u)) / b) * b;
    }
    if (c->cap_bytes && n > c->cap_bytes) n = c->cap_bytes;
    return n;
}

int luaport_rom_fnv_probe(void *G, void *D,
                          const char *path,
                          const luaport_rom_fnv_probe_contract_t *contract,
                          unsigned char *scratch, u32 scratch_bytes,
                          luaport_rom_fnv_probe_result_t *out)
{
    luaport_rom_fnv_probe_result_t r;
    s32 fd;
    s64 sz;
    u32 bytes_to_hash;
    u32 bytes_from_file_total;
    u32 h;
    u32 chunk;
    u64 t0 = 0;
    u32 i;

    /* Explicit zero-init every field; we overwrite on OK below. */
    for (i = 0; i < sizeof(r); i++) ((unsigned char *)&r)[i] = 0;

    if (!out) return LPROM_FNV_UNAVAILABLE_PATH; /* caller contract: out non-NULL */
    *out = r;

    if (!path || !*path) { out->status = LPROM_FNV_UNAVAILABLE_PATH; return out->status; }
    if (!scratch || scratch_bytes < LUAPORT_ROM_FNV_PROBE_SCRATCH_MIN) {
        out->status = LPROM_FNV_REFUSED_SCRATCH; return out->status;
    }
    if (!luaport_rom_fnv_probe_contract_is_valid(contract, scratch_bytes)) {
        out->status = LPROM_FNV_REFUSED_CONTRACT; return out->status;
    }
    if (!lprom_api_ensure(G, D)) {
        out->status = LPROM_FNV_REFUSED_SYSCALL; return out->status;
    }

#ifndef LUAPORT_SAVE_HOSTED
    t0 = plat_time_us();
#endif

    fd = (s32)NC(G, LPA.open, (u64)path, (u64)LPROM_O_RDONLY, 0, 0, 0, 0);
    if (fd < 0) { out->status = LPROM_FNV_REFUSED_OPEN; return out->status; }

    sz = (s64)NC(G, LPA.seek, (u64)fd, 0, (u64)LPROM_SEEK_END, 0, 0, 0);
    if (sz < 0) {
        NC(G, LPA.close, (u64)fd, 0, 0, 0, 0, 0);
        out->status = LPROM_FNV_REFUSED_SEEK; return out->status;
    }
    if (sz == 0) {
        NC(G, LPA.close, (u64)fd, 0, 0, 0, 0, 0);
        out->status = LPROM_FNV_REFUSED_SIZE_ZERO; return out->status;
    }
    if (sz > (s64)contract->max_file_bytes) {
        out->file_size = (sz > (s64)0xFFFFFFFFu) ? 0xFFFFFFFFu : (u32)sz;
        NC(G, LPA.close, (u64)fd, 0, 0, 0, 0, 0);
        out->status = LPROM_FNV_REFUSED_SIZE_OVERFLOW; return out->status;
    }
    if (NC(G, LPA.seek, (u64)fd, 0, (u64)LPROM_SEEK_SET, 0, 0, 0) != 0) {
        NC(G, LPA.close, (u64)fd, 0, 0, 0, 0, 0);
        out->status = LPROM_FNV_REFUSED_SEEK; return out->status;
    }

    out->file_size = (u32)sz;
    bytes_to_hash  = luaport_rom_fnv_probe_plan_bytes(out->file_size, contract);
    bytes_from_file_total = (bytes_to_hash < out->file_size) ? bytes_to_hash : out->file_size;

    chunk = contract->read_chunk_size;
    if (chunk > scratch_bytes) chunk = scratch_bytes;

    h = contract->fnv_seed;

    /* Pass 1: hash file bytes, chunk by chunk, up to bytes_from_file_total. */
    {
        u32 remaining = bytes_from_file_total;
        while (remaining > 0) {
            u32 want = (remaining < chunk) ? remaining : chunk;
            s64 got = (s64)NC(G, LPA.read, (u64)fd, (u64)scratch, (u64)want, 0, 0, 0);
            if (got < 0) {
                NC(G, LPA.close, (u64)fd, 0, 0, 0, 0, 0);
                out->status = LPROM_FNV_REFUSED_READ_ERROR; return out->status;
            }
            if (got == 0 || (u32)got != want) {
                /* Short read inside the measured range is fail-closed: the
                 * caller cannot trust a partial hash. */
                NC(G, LPA.close, (u64)fd, 0, 0, 0, 0, 0);
                out->status = LPROM_FNV_REFUSED_SHORT_READ; return out->status;
            }
            h = lprom_fnv_bytes(h, contract->fnv_prime, scratch, (u32)got);
            out->bytes_from_file += (u32)got;
            out->read_cycles++;
            remaining -= (u32)got;
        }
    }

    NC(G, LPA.close, (u64)fd, 0, 0, 0, 0, 0);

    /* Pass 2: pure padding beyond EOF, deterministic (no syscalls). */
    if (bytes_to_hash > bytes_from_file_total) {
        u32 pad_n = bytes_to_hash - bytes_from_file_total;
        h = lprom_fnv_pad(h, contract->fnv_prime, contract->pad_byte, pad_n);
        out->bytes_from_padding = pad_n;
    }

    out->bytes_hashed = out->bytes_from_file + out->bytes_from_padding;
    out->fnv32        = h;
    out->status       = LPROM_FNV_OK;

#ifndef LUAPORT_SAVE_HOSTED
    {
        u64 t1 = plat_time_us();
        u64 el = (t1 > t0) ? (t1 - t0) : 0;
        out->elapsed_us = (el > (u64)0xFFFFFFFFu) ? 0xFFFFFFFFu : (u32)el;
    }
#else
    (void)t0;
    out->elapsed_us = 0;
#endif

    return out->status;
}
