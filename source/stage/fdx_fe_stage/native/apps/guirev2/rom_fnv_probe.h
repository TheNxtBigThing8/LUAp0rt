#ifndef LUAPORT_ROM_FNV_PROBE_H
#define LUAPORT_ROM_FNV_PROBE_H

/* LUAp0rt UNIVERSAL ROM-FINGERPRINT PROBE.
 *
 * ***** SCOPE: Phase 3D0.5 — closes R-01 from the Phase 3D0 first-real-mirror
 * readiness audit.
 *
 * A READ-ONLY, SYSTEM-NEUTRAL service that computes a reproducible FNV-1a 32
 * fingerprint of a ROM file on disk under a caller-supplied byte-range
 * contract. The contract parameters make the function emulator-agnostic:
 * GBA, SNES, GameCube and any future consumer configure their own rounding
 * boundary, padding byte, size cap and FNV constants. The service itself
 * contains NO system-specific knowledge.
 *
 * ***** SAFETY CONTRACT (mapped per operator directive):
 *   1. READ-ONLY. Every open uses O_RDONLY. The service NEVER opens a file
 *      for write, NEVER renames, NEVER unlinks, NEVER mkdirs. The only
 *      syscalls used are open / read / lseek / close.
 *   2. NO MOUNTS. The service NEVER calls mount / unmount / mkdir on a
 *      filesystem root. It operates on whatever path the caller provides.
 *   3. BOUNDED. The caller supplies a scratch buffer of at least
 *      LUAPORT_ROM_FNV_PROBE_SCRATCH_MIN bytes used for every chunked read.
 *      The service NEVER allocates.
 *   4. SIZE-GATED. A file larger than contract.max_file_bytes is REFUSED
 *      (not truncated silently). A file of size 0 is REFUSED.
 *   5. CAPPED HASH. contract.cap_bytes bounds the maximum bytes hashed
 *      (0 = unbounded). This models consumers like the pinned GBA save
 *      stack that hash only min(gamepak_size, 1 MiB).
 *   6. DETERMINISTIC PADDING. When the hashed-byte target exceeds the
 *      file's actual size (because the target was rounded up to a
 *      boundary), the remaining bytes are hashed as contract.pad_byte.
 *      The caller controls round_boundary_bytes + pad_byte; the service
 *      NEVER guesses them.
 *   7. SESSION-NEUTRAL. The result struct is a plain POD; the service
 *      keeps NO per-call static state. The caller owns session binding
 *      (see main.c g_rom_fnv_probe below).
 *   8. UDP-SAFE. All numeric fields are u32 or signed status; no large
 *      strings are copied around.
 *   9. FAIL-CLOSED. Any syscall refusal, short read, size overflow or
 *      invalid contract leaves out->status set to the specific refusal
 *      code and out->bytes_hashed / out->fnv32 explicitly zeroed. The
 *      caller MUST check status before trusting any other field.
 *  10. REPRODUCIBLE. Two invocations on the same file with the same
 *      contract produce byte-identical results (same bytes_hashed +
 *      same fnv32).
 */

#ifdef LUAPORT_SAVE_HOSTED
#  include "tools/save_harness_shim.h"
#else
#  include "../../../../LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/core.h"
#endif

/* Minimum chunked-read buffer. */
#define LUAPORT_ROM_FNV_PROBE_SCRATCH_MIN    4096u

/* Status codes. 0 = OK; negative = refused / unavailable. See three-way
 * verifier outcomes documented in main.c. */
#define LPROM_FNV_OK                      0
#define LPROM_FNV_UNAVAILABLE_PATH       -1   /* path NULL / empty */
#define LPROM_FNV_REFUSED_CONTRACT       -2   /* invalid contract (zero prime, bad boundary) */
#define LPROM_FNV_REFUSED_SCRATCH        -3   /* scratch too small or NULL */
#define LPROM_FNV_REFUSED_SYSCALL        -4   /* kernel syscalls not resolvable */
#define LPROM_FNV_REFUSED_OPEN           -5   /* sceKernelOpen refused */
#define LPROM_FNV_REFUSED_SEEK           -6   /* sceKernelLseek refused */
#define LPROM_FNV_REFUSED_SIZE_ZERO      -7   /* file size is 0 */
#define LPROM_FNV_REFUSED_SIZE_OVERFLOW  -8   /* file size exceeds contract.max_file_bytes */
#define LPROM_FNV_REFUSED_READ_ERROR     -9   /* sceKernelRead returned error */
#define LPROM_FNV_REFUSED_SHORT_READ    -10   /* kernel returned fewer bytes than requested
                                                 before the end of the measured file size */

/* Contract: emulator-specific parameters for the hash computation. */
typedef struct {
    u32 round_boundary_bytes;    /* 0 = no rounding; non-zero = bytes_to_hash is rounded up
                                    to this boundary before cap_bytes is applied */
    u8  pad_byte;                /* byte value used when hashed-bytes > file_size
                                    (deterministic padding beyond EOF) */
    u8  _pad[3];
    u32 cap_bytes;               /* 0 = unbounded; non-zero = upper bound on bytes hashed */
    u32 max_file_bytes;          /* hard upper file-size gate; 0 = reject any file */
    u32 fnv_seed;                /* typically 2166136261 (FNV-1a 32) */
    u32 fnv_prime;               /* typically 16777619   (FNV-1a 32) */
    u32 read_chunk_size;         /* bytes per sceKernelRead; clamped to scratch size */
} luaport_rom_fnv_probe_contract_t;

/* Result: a plain POD. */
typedef struct {
    int    status;               /* LPROM_FNV_* code */
    u32    file_size;            /* bytes actually on disk (0 if open/seek failed) */
    u32    bytes_hashed;         /* total bytes fed to FNV, including padding */
    u32    bytes_from_file;      /* bytes read from the file (<= bytes_hashed) */
    u32    bytes_from_padding;   /* contract.pad_byte bytes hashed after EOF */
    u32    fnv32;                /* final FNV-1a 32 (0 on refusal) */
    u32    elapsed_us;           /* measured wall-clock time */
    u32    read_cycles;          /* number of sceKernelRead invocations */
} luaport_rom_fnv_probe_result_t;

/* Pure, side-effect-free. Validates the contract and canonicalizes
 * optional fields (e.g. clamps read_chunk_size to scratch_bytes).
 * Returns 1 if the (contract, scratch_bytes) pair is self-consistent;
 * 0 otherwise. Used by hosted tests and by the probe itself. */
int luaport_rom_fnv_probe_contract_is_valid(
    const luaport_rom_fnv_probe_contract_t *contract, u32 scratch_bytes);

/* Pure. Computes bytes_to_hash from (file_size, contract) without any
 * syscall: file_size rounded up to contract.round_boundary_bytes (when
 * non-zero), then capped at contract.cap_bytes (when non-zero). Returns
 * 0 on invalid inputs. Used by hosted tests and by the probe itself. */
u32 luaport_rom_fnv_probe_plan_bytes(u32 file_size,
    const luaport_rom_fnv_probe_contract_t *contract);

/* Main entry point. Opens `path` O_RDONLY, measures file size, computes
 * bytes-to-hash from the contract, feeds file bytes + pad bytes into
 * FNV-1a, closes the file, writes `out`.
 *
 * G / D are the LUAp0rt runtime handles (used by the kernel-call shim).
 * path must be a NUL-terminated absolute path; the caller is responsible
 * for prefix validation (ROM path allow-list, etc.).
 * scratch[scratch_bytes] is the chunked-read buffer; scratch_bytes must
 *   be >= LUAPORT_ROM_FNV_PROBE_SCRATCH_MIN.
 *
 * Returns the status code (also mirrored in out->status). Fail-closed:
 * on any refusal out->fnv32 = 0 and out->bytes_hashed = 0. */
int luaport_rom_fnv_probe(void *G, void *D,
                          const char *path,
                          const luaport_rom_fnv_probe_contract_t *contract,
                          unsigned char *scratch, u32 scratch_bytes,
                          luaport_rom_fnv_probe_result_t *out);

#endif
