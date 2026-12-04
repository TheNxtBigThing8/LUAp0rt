/* LUAp0rt ROM-FNV PROBE PERSISTENCE — Phase 3D0.5 FIX2.
 *
 * FIX2 upgrades FIX1 with three invariants that close the Phase 3D1
 * audit's finding (same-game relaunched with unchanged inventory +
 * failed/absent new ARM write → stale three-way match):
 *
 *   I1. Pre-arm invalidation. Every ARM calls
 *       `luaport_save_unlink_reserved` on BOTH the main record and
 *       the FIX2 guard file BEFORE writing anything. This wipes all
 *       three generations (final + .ok + .bak) so the universal
 *       `save_preflight_recover` path cannot promote a stale .bak.
 *       A failed unlink is fatal to this arm (LPROM_FNV_PERSIST_
 *       ARM_UNLINK_FAILED); the ARM does NOT write on top of
 *       potentially-recoverable stale data.
 *
 *   I2. Freshness guard. The ARM writes a 32-byte guard file
 *       (`guard.bin`) that carries the SAME `fresh_nonce` as the
 *       main record. The observer requires BOTH files and refuses
 *       any state where the two nonces disagree. Because the guard
 *       is written LAST, a failed main-record write (I2 skipped)
 *       leaves no guard at all → observer reports GUARD_MISSING →
 *       STALE. A failed guard write leaves the main record without
 *       its lock → same outcome.
 *
 *   I3. Pre-arm unlink order. The guard is unlinked FIRST, the main
 *       record SECOND. If guard unlink fails, main record is still
 *       present but the orphaned-old-guard would have the OLD nonce,
 *       which the observer would catch as GUARD_MISMATCH. The
 *       order also minimises the window in which an "orphan main
 *       record + no guard" is on disk.
 *
 * See rom_fnv_probe_persist.h for the full safety contract.
 */

#include "rom_fnv_probe_persist.h"

/* FNV-1a 32 — project-wide constants. */
#define LPROM_FNV_PERSIST_FNV_SEED   2166136261u
#define LPROM_FNV_PERSIST_FNV_PRIME  16777619u

/* Main record offsets. */
#define O_MAGIC        0x00u
#define O_VERSION      0x04u
#define O_BIND_DIG31   0x08u
#define O_BIND_NONCE   0x0Cu
#define O_PROBE_STAT   0x10u
#define O_FILE_SIZE    0x14u
#define O_BYTES_HASH   0x18u
#define O_BYTES_FILE   0x1Cu
#define O_BYTES_PAD    0x20u
#define O_FNV32        0x24u
#define O_ELAPSED      0x28u
#define O_READ_CYC     0x2Cu
#define O_PATH         0x30u
/* FIX2: fresh_nonce carved from the previous 12-byte reserved slot. */
#define O_FRESH_LO     0x130u
#define O_FRESH_HI     0x134u
/* FIX2B: session-anchor (expected `g_lpl->launches` at RETURN time) carved
 * from the previous 4-byte reserved slot. Observer compares to the current
 * `g_lpl->launches`; mismatch -> LAUNCH_MISMATCH -> STALE. */
#define O_LAUNCHES     0x138u
#define O_BODY_FNV     0x13Cu       /* body_fnv covers bytes 0..O_BODY_FNV-1 = 316 */
#define BODY_COVERED   O_BODY_FNV

/* Guard record offsets (32 bytes). */
#define G_MAGIC        0x00u
#define G_VERSION      0x04u
#define G_FRESH_LO     0x08u
#define G_FRESH_HI     0x0Cu
#define G_BIND_DIG31   0x10u
#define G_RESERVED     0x14u
#define G_BODY_FNV     0x1Cu
#define GUARD_BODY_COVERED  G_BODY_FNV

/* Little-endian u32 pack/unpack. */
static void put_u32(unsigned char *p, unsigned int v)
{
    p[0] = (unsigned char)(v & 0xFFu);
    p[1] = (unsigned char)((v >> 8) & 0xFFu);
    p[2] = (unsigned char)((v >> 16) & 0xFFu);
    p[3] = (unsigned char)((v >> 24) & 0xFFu);
}
static unsigned int get_u32(const unsigned char *p)
{
    return ((unsigned int)p[0])
        | (((unsigned int)p[1]) << 8)
        | (((unsigned int)p[2]) << 16)
        | (((unsigned int)p[3]) << 24);
}

unsigned int luaport_rom_fnv_probe_persist_body_fnv(
    const unsigned char *p, unsigned int n)
{
    unsigned int h = LPROM_FNV_PERSIST_FNV_SEED;
    unsigned int i;
    if (!p) return 0u;
    for (i = 0; i < n; i++) {
        h ^= (unsigned int)p[i];
        h *= LPROM_FNV_PERSIST_FNV_PRIME;
    }
    return h;
}

static void zero_bytes(unsigned char *p, unsigned int n)
{
    unsigned int i;
    for (i = 0; i < n; i++) p[i] = 0;
}

int luaport_rom_fnv_probe_persist_serialize(
    const luaport_rom_fnv_probe_result_t *probe,
    const char *path,
    unsigned int bind_digest31,
    unsigned int bind_nonce_lo,
    unsigned int fresh_nonce_lo,
    unsigned int fresh_nonce_hi,
    unsigned int expected_launches,
    unsigned char *out, unsigned int out_cap)
{
    unsigned int i;
    unsigned int plen;
    if (!probe || !out || out_cap < LPROM_FNV_PERSIST_BYTES) return 0;

    zero_bytes(out, LPROM_FNV_PERSIST_BYTES);

    put_u32(out + O_MAGIC,      LPROM_FNV_PERSIST_MAGIC);
    put_u32(out + O_VERSION,    LPROM_FNV_PERSIST_VERSION);
    put_u32(out + O_BIND_DIG31, bind_digest31 & 0x7FFFFFFFu);
    put_u32(out + O_BIND_NONCE, bind_nonce_lo);
    put_u32(out + O_PROBE_STAT, (unsigned int)probe->status);
    put_u32(out + O_FILE_SIZE,  probe->file_size);
    put_u32(out + O_BYTES_HASH, probe->bytes_hashed);
    put_u32(out + O_BYTES_FILE, probe->bytes_from_file);
    put_u32(out + O_BYTES_PAD,  probe->bytes_from_padding);
    put_u32(out + O_FNV32,      probe->fnv32);
    put_u32(out + O_ELAPSED,    probe->elapsed_us);
    put_u32(out + O_READ_CYC,   probe->read_cycles);

    plen = 0;
    if (path) {
        while (plen < (LPROM_FNV_PERSIST_PATH_MAX - 1u) && path[plen]) {
            out[O_PATH + plen] = (unsigned char)path[plen];
            plen++;
        }
    }
    out[O_PATH + plen] = 0;
    for (i = plen + 1; i < LPROM_FNV_PERSIST_PATH_MAX; i++) out[O_PATH + i] = 0;

    /* FIX2: carve fresh_nonce into the previous 12-byte reserved slot. */
    put_u32(out + O_FRESH_LO, fresh_nonce_lo);
    put_u32(out + O_FRESH_HI, fresh_nonce_hi);
    /* FIX2B: session-anchor (expected g_lpl->launches at RETURN). */
    put_u32(out + O_LAUNCHES, expected_launches);

    put_u32(out + O_BODY_FNV,
        luaport_rom_fnv_probe_persist_body_fnv(out, BODY_COVERED));

    return 1;
}

int luaport_rom_fnv_probe_persist_serialize_guard(
    unsigned int bind_digest31,
    unsigned int fresh_nonce_lo,
    unsigned int fresh_nonce_hi,
    unsigned char *out, unsigned int out_cap)
{
    if (!out || out_cap < LPROM_FNV_PERSIST_GUARD_BYTES) return 0;
    zero_bytes(out, LPROM_FNV_PERSIST_GUARD_BYTES);

    put_u32(out + G_MAGIC,      LPROM_FNV_PERSIST_GUARD_MAGIC);
    put_u32(out + G_VERSION,    LPROM_FNV_PERSIST_GUARD_VERSION);
    put_u32(out + G_FRESH_LO,   fresh_nonce_lo);
    put_u32(out + G_FRESH_HI,   fresh_nonce_hi);
    put_u32(out + G_BIND_DIG31, bind_digest31 & 0x7FFFFFFFu);
    /* G_RESERVED stays zeroed by the zero_bytes above. */
    put_u32(out + G_BODY_FNV,
        luaport_rom_fnv_probe_persist_body_fnv(out, GUARD_BODY_COVERED));
    return 1;
}

int luaport_rom_fnv_probe_persist_deserialize_guard(
    const unsigned char *in, unsigned int in_bytes,
    unsigned int *out_fresh_nonce_lo,
    unsigned int *out_fresh_nonce_hi,
    unsigned int *out_bind_digest31,
    unsigned int *out_computed_fnv32,
    unsigned int *out_recorded_fnv32)
{
    unsigned int magic, version, recorded, computed;
    if (out_fresh_nonce_lo) *out_fresh_nonce_lo = 0;
    if (out_fresh_nonce_hi) *out_fresh_nonce_hi = 0;
    if (out_bind_digest31)  *out_bind_digest31  = 0;
    if (out_computed_fnv32) *out_computed_fnv32 = 0;
    if (out_recorded_fnv32) *out_recorded_fnv32 = 0;

    if (!in) return LPROM_FNV_PERSIST_OBS_INPUT;
    if (in_bytes != LPROM_FNV_PERSIST_GUARD_BYTES)
        return LPROM_FNV_PERSIST_OBS_GUARD_CORRUPT;
    magic   = get_u32(in + G_MAGIC);
    version = get_u32(in + G_VERSION);
    if (magic != LPROM_FNV_PERSIST_GUARD_MAGIC ||
        version != LPROM_FNV_PERSIST_GUARD_VERSION)
        return LPROM_FNV_PERSIST_OBS_GUARD_CORRUPT;
    recorded = get_u32(in + G_BODY_FNV);
    computed = luaport_rom_fnv_probe_persist_body_fnv(in, GUARD_BODY_COVERED);
    if (out_recorded_fnv32) *out_recorded_fnv32 = recorded;
    if (out_computed_fnv32) *out_computed_fnv32 = computed;
    if (recorded != computed) return LPROM_FNV_PERSIST_OBS_GUARD_CORRUPT;

    if (out_fresh_nonce_lo) *out_fresh_nonce_lo = get_u32(in + G_FRESH_LO);
    if (out_fresh_nonce_hi) *out_fresh_nonce_hi = get_u32(in + G_FRESH_HI);
    if (out_bind_digest31)  *out_bind_digest31  = get_u32(in + G_BIND_DIG31) & 0x7FFFFFFFu;
    return LPROM_FNV_PERSIST_OBS_OK;
}

int luaport_rom_fnv_probe_persist_deserialize(
    const unsigned char *in, unsigned int in_bytes,
    unsigned int caller_bind_digest31,
    luaport_rom_fnv_probe_persist_observe_t *out)
{
    unsigned int i;
    unsigned int plen;
    unsigned int magic;
    unsigned int version;
    unsigned int recorded_fnv;
    unsigned int computed_fnv;

    if (!out) return LPROM_FNV_PERSIST_OBS_INPUT;
    for (i = 0; i < sizeof(*out); i++) ((unsigned char *)out)[i] = 0;
    out->caller_bind_digest31 = caller_bind_digest31 & 0x7FFFFFFFu;

    if (!in) return (out->status = LPROM_FNV_PERSIST_OBS_INPUT);
    if (in_bytes != LPROM_FNV_PERSIST_BYTES)
        return (out->status = LPROM_FNV_PERSIST_OBS_FORMAT_INVALID);
    out->serialized_bytes = in_bytes;

    magic   = get_u32(in + O_MAGIC);
    version = get_u32(in + O_VERSION);
    if (magic != LPROM_FNV_PERSIST_MAGIC ||
        version != LPROM_FNV_PERSIST_VERSION)
        return (out->status = LPROM_FNV_PERSIST_OBS_FORMAT_INVALID);

    recorded_fnv = get_u32(in + O_BODY_FNV);
    computed_fnv = luaport_rom_fnv_probe_persist_body_fnv(in, BODY_COVERED);
    out->recorded_body_fnv32 = recorded_fnv;
    out->computed_body_fnv32 = computed_fnv;
    if (recorded_fnv != computed_fnv)
        return (out->status = LPROM_FNV_PERSIST_OBS_BODY_CORRUPT);

    out->observed_bind_digest31 = get_u32(in + O_BIND_DIG31) & 0x7FFFFFFFu;
    if (out->observed_bind_digest31 != out->caller_bind_digest31)
        return (out->status = LPROM_FNV_PERSIST_OBS_STALE);

    out->restored.status             = (int)get_u32(in + O_PROBE_STAT);
    out->restored.file_size          = get_u32(in + O_FILE_SIZE);
    out->restored.bytes_hashed       = get_u32(in + O_BYTES_HASH);
    out->restored.bytes_from_file    = get_u32(in + O_BYTES_FILE);
    out->restored.bytes_from_padding = get_u32(in + O_BYTES_PAD);
    out->restored.fnv32              = get_u32(in + O_FNV32);
    out->restored.elapsed_us         = get_u32(in + O_ELAPSED);
    out->restored.read_cycles        = get_u32(in + O_READ_CYC);

    out->record_fresh_nonce_lo       = get_u32(in + O_FRESH_LO);
    out->record_fresh_nonce_hi       = get_u32(in + O_FRESH_HI);
    out->record_expected_launches    = get_u32(in + O_LAUNCHES);

    plen = 0;
    while (plen < (LPROM_FNV_PERSIST_PATH_MAX - 1u) && in[O_PATH + plen]) {
        out->restored_path[plen] = (char)in[O_PATH + plen];
        plen++;
    }
    out->restored_path[plen] = 0;

    return (out->status = LPROM_FNV_PERSIST_OBS_OK);
}

int luaport_rom_fnv_probe_persist_arm(void *G, void *D,
    const luaport_rom_fnv_probe_result_t *probe,
    const char *path,
    unsigned int bind_digest31,
    unsigned int bind_nonce_lo,
    unsigned long long fresh_nonce,
    unsigned int expected_launches,
    unsigned char *scratch, unsigned int scratch_bytes,
    unsigned long long save_nonce,
    luaport_rom_fnv_probe_persist_arm_t *out)
{
    unsigned int i;
    int wrc;
    int grc;
    int urc_main, urc_guard;
    luaport_save_result_t sres;
    unsigned char *save_scratch;
    unsigned int   save_scratch_bytes;
    unsigned int   fresh_lo;
    unsigned int   fresh_hi;

    if (!out) return LPROM_FNV_PERSIST_ARM_INPUT;
    for (i = 0; i < sizeof(*out); i++) ((unsigned char *)out)[i] = 0;

    if (!probe || !scratch || scratch_bytes < LPROM_FNV_PERSIST_SCRATCH_MIN)
        return (out->status = LPROM_FNV_PERSIST_ARM_INPUT);

    fresh_lo = (unsigned int)(fresh_nonce & 0xFFFFFFFFull);
    fresh_hi = (unsigned int)((fresh_nonce >> 32) & 0xFFFFFFFFull);
    out->fresh_nonce_lo = fresh_lo;
    out->fresh_nonce_hi = fresh_hi;
    out->bind_digest31  = bind_digest31 & 0x7FFFFFFFu;

    /* I1 + I3: pre-arm invalidation in STRICT ORDER (guard first,
     * main second). If either unlink refuses, the arm fails fast so
     * a stale snapshot cannot survive this attempt. */
    urc_guard = luaport_save_unlink_reserved(G, D,
                                             LPROM_FNV_PERSIST_SYSTEM_LABEL,
                                             LPROM_FNV_PERSIST_GAME_ID,
                                             LPROM_FNV_PERSIST_GUARD_FILE_NAME);
    out->unlink_guard_status = urc_guard;
    if (urc_guard == LPS_ERR_MOUNT || urc_guard == LPS_ERR_SYSCALL)
        return (out->status = LPROM_FNV_PERSIST_ARM_UNAVAILABLE);
    if (urc_guard != LPS_OK)
        return (out->status = LPROM_FNV_PERSIST_ARM_UNLINK_FAILED);

    urc_main = luaport_save_unlink_reserved(G, D,
                                            LPROM_FNV_PERSIST_SYSTEM_LABEL,
                                            LPROM_FNV_PERSIST_GAME_ID,
                                            LPROM_FNV_PERSIST_FILE_NAME);
    out->unlink_main_status = urc_main;
    if (urc_main == LPS_ERR_MOUNT || urc_main == LPS_ERR_SYSCALL)
        return (out->status = LPROM_FNV_PERSIST_ARM_UNAVAILABLE);
    if (urc_main != LPS_OK)
        return (out->status = LPROM_FNV_PERSIST_ARM_UNLINK_FAILED);

    /* Serialize + write the main record. */
    if (!luaport_rom_fnv_probe_persist_serialize(
            probe, path, bind_digest31, bind_nonce_lo,
            fresh_lo, fresh_hi, expected_launches,
            scratch, LPROM_FNV_PERSIST_BYTES))
        return (out->status = LPROM_FNV_PERSIST_ARM_INPUT);

    out->serialized_bytes = LPROM_FNV_PERSIST_BYTES;
    out->body_fnv32       = get_u32(scratch + O_BODY_FNV);

    save_scratch        = scratch + LPROM_FNV_PERSIST_BYTES;
    save_scratch_bytes  = scratch_bytes - LPROM_FNV_PERSIST_BYTES;

    for (i = 0; i < sizeof(sres); i++) ((unsigned char *)&sres)[i] = 0;
    wrc = luaport_save_write_reserved(G, D,
                                      LPROM_FNV_PERSIST_SYSTEM_LABEL,
                                      LPROM_FNV_PERSIST_GAME_ID,
                                      LPROM_FNV_PERSIST_FILE_NAME,
                                      scratch, LPROM_FNV_PERSIST_BYTES,
                                      save_scratch, save_scratch_bytes,
                                      save_nonce,
                                      &sres);
    out->save_status = wrc;
    for (i = 0; i < LUAPORT_SAVE_PATH_MAX; i++)
        out->path[i] = sres.final_path[i];

    if (wrc == LPS_ERR_MOUNT || wrc == LPS_ERR_SYSCALL)
        return (out->status = LPROM_FNV_PERSIST_ARM_UNAVAILABLE);
    if (wrc != LPS_OK)
        return (out->status = LPROM_FNV_PERSIST_ARM_WRITE_FAILED);

    /* I2: write the FIX2 guard LAST so any earlier failure leaves no
     * matching lock on disk. The guard reuses the first 32 bytes of
     * `scratch` for its own serialization. */
    if (!luaport_rom_fnv_probe_persist_serialize_guard(
            bind_digest31, fresh_lo, fresh_hi,
            scratch, LPROM_FNV_PERSIST_GUARD_BYTES))
        return (out->status = LPROM_FNV_PERSIST_ARM_GUARD_FAILED);
    out->guard_fnv32 = get_u32(scratch + G_BODY_FNV);

    for (i = 0; i < sizeof(sres); i++) ((unsigned char *)&sres)[i] = 0;
    grc = luaport_save_write_reserved(G, D,
                                      LPROM_FNV_PERSIST_SYSTEM_LABEL,
                                      LPROM_FNV_PERSIST_GAME_ID,
                                      LPROM_FNV_PERSIST_GUARD_FILE_NAME,
                                      scratch, LPROM_FNV_PERSIST_GUARD_BYTES,
                                      save_scratch, save_scratch_bytes,
                                      save_nonce ^ 0x9E3779B97F4A7C15ULL,
                                      &sres);
    out->guard_save_status = grc;
    for (i = 0; i < LUAPORT_SAVE_PATH_MAX; i++)
        out->guard_path[i] = sres.final_path[i];
    if (grc != LPS_OK) {
        /* Main record is present with the new fresh_nonce, guard is
         * either absent or stale. Observer will report GUARD_MISSING
         * or GUARD_MISMATCH → STALE. */
        return (out->status = LPROM_FNV_PERSIST_ARM_GUARD_FAILED);
    }
    return (out->status = LPROM_FNV_PERSIST_ARM_OK);
}

int luaport_rom_fnv_probe_persist_observe(void *G, void *D,
    unsigned int caller_bind_digest31,
    unsigned int caller_current_launches,
    unsigned char *scratch, unsigned int scratch_bytes,
    luaport_rom_fnv_probe_persist_observe_t *out)
{
    unsigned int i;
    int rrc;
    int grc;
    unsigned int read_bytes;
    unsigned int guard_read_bytes;
    unsigned char *guard_scratch;

    if (!out) return LPROM_FNV_PERSIST_OBS_INPUT;
    for (i = 0; i < sizeof(*out); i++) ((unsigned char *)out)[i] = 0;
    out->caller_bind_digest31   = caller_bind_digest31 & 0x7FFFFFFFu;
    out->caller_current_launches = caller_current_launches;

    if (!scratch || scratch_bytes < LPROM_FNV_PERSIST_SCRATCH_MIN)
        return (out->status = LPROM_FNV_PERSIST_OBS_INPUT);

    /* Main record first: if it is missing, NOT_FOUND short-circuits
     * every downstream check (nothing to validate). */
    read_bytes = 0;
    rrc = luaport_save_read_reserved(G, D,
                                     LPROM_FNV_PERSIST_SYSTEM_LABEL,
                                     LPROM_FNV_PERSIST_GAME_ID,
                                     LPROM_FNV_PERSIST_FILE_NAME,
                                     scratch, LPROM_FNV_PERSIST_BYTES, &read_bytes);
    out->read_status = rrc;
    if (rrc == LPS_ERR_NOT_FOUND)
        return (out->status = LPROM_FNV_PERSIST_OBS_NOT_FOUND);
    if (rrc == LPS_ERR_MOUNT || rrc == LPS_ERR_SYSCALL)
        return (out->status = LPROM_FNV_PERSIST_OBS_UNAVAILABLE);
    if (rrc != LPS_OK)
        return (out->status = LPROM_FNV_PERSIST_OBS_FORMAT_INVALID);

    {
        int drc = luaport_rom_fnv_probe_persist_deserialize(
            scratch, read_bytes, caller_bind_digest31, out);
        /* deserialize zeros *out and only restores caller_bind_digest31.
         * Restore the FIX2B caller_current_launches here so the later
         * cross-check has the right value. */
        out->caller_current_launches = caller_current_launches;
        if (drc != LPROM_FNV_PERSIST_OBS_OK) return drc;
    }
    /* Main record passed magic / version / body-FNV / bind-digest.
     * Now read the FIX2 guard file, validate, and cross-check the
     * fresh_nonce pair. */
    guard_scratch = scratch + LPROM_FNV_PERSIST_BYTES;
    guard_read_bytes = 0;
    grc = luaport_save_read_reserved(G, D,
                                     LPROM_FNV_PERSIST_SYSTEM_LABEL,
                                     LPROM_FNV_PERSIST_GAME_ID,
                                     LPROM_FNV_PERSIST_GUARD_FILE_NAME,
                                     guard_scratch,
                                     LPROM_FNV_PERSIST_GUARD_BYTES,
                                     &guard_read_bytes);
    out->guard_read_status = grc;
    if (grc == LPS_ERR_NOT_FOUND) {
        /* Main record present + guard absent -> stale by construction. */
        /* Clear `restored` so the caller cannot mistakenly apply it. */
        for (i = 0; i < sizeof(out->restored); i++) ((unsigned char *)&out->restored)[i] = 0;
        for (i = 0; i < sizeof(out->restored_path); i++) out->restored_path[i] = 0;
        return (out->status = LPROM_FNV_PERSIST_OBS_GUARD_MISSING);
    }
    if (grc == LPS_ERR_MOUNT || grc == LPS_ERR_SYSCALL)
        return (out->status = LPROM_FNV_PERSIST_OBS_UNAVAILABLE);
    if (grc != LPS_OK)
        return (out->status = LPROM_FNV_PERSIST_OBS_GUARD_CORRUPT);
    out->guard_bytes = guard_read_bytes;

    {
        unsigned int gcomp = 0, grec = 0;
        int gdec = luaport_rom_fnv_probe_persist_deserialize_guard(
            guard_scratch, guard_read_bytes,
            &out->guard_fresh_nonce_lo,
            &out->guard_fresh_nonce_hi,
            &out->guard_bind_digest31,
            &gcomp, &grec);
        out->computed_guard_fnv32 = gcomp;
        out->recorded_guard_fnv32 = grec;
        if (gdec != LPROM_FNV_PERSIST_OBS_OK) {
            for (i = 0; i < sizeof(out->restored); i++) ((unsigned char *)&out->restored)[i] = 0;
            for (i = 0; i < sizeof(out->restored_path); i++) out->restored_path[i] = 0;
            return (out->status = LPROM_FNV_PERSIST_OBS_GUARD_CORRUPT);
        }
    }

    if (out->record_fresh_nonce_lo != out->guard_fresh_nonce_lo ||
        out->record_fresh_nonce_hi != out->guard_fresh_nonce_hi ||
        out->guard_bind_digest31   != out->observed_bind_digest31) {
        for (i = 0; i < sizeof(out->restored); i++) ((unsigned char *)&out->restored)[i] = 0;
        for (i = 0; i < sizeof(out->restored_path); i++) out->restored_path[i] = 0;
        return (out->status = LPROM_FNV_PERSIST_OBS_GUARD_MISMATCH);
    }

    /* FIX2B: session-anchor cross-check. The record's expected_launches
     * must match the caller's current g_lpl->launches. The Lua shell is
     * the exclusive authority for `launches` -- the ARM cannot forge
     * this value from frontend .bss alone -- so a mismatch is proof the
     * side-file was NOT written by the immediately-prior ARM this
     * session. */
    if (out->record_expected_launches != out->caller_current_launches) {
        for (i = 0; i < sizeof(out->restored); i++) ((unsigned char *)&out->restored)[i] = 0;
        for (i = 0; i < sizeof(out->restored_path); i++) out->restored_path[i] = 0;
        return (out->status = LPROM_FNV_PERSIST_OBS_LAUNCH_MISMATCH);
    }

    return (out->status = LPROM_FNV_PERSIST_OBS_OK);
}
