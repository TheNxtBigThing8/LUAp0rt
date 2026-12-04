/* LUAp0rt Phase 3C0 GBA adapter for the universal read-only USB
 * mirror eligibility gate.
 * See gba_save_mirror_eligibility.h for the contract.
 *
 * This translation unit carries all GBA-specific knowledge: GBA-ID
 * identity, /savedata0/gba revalidation path, "gba" system label
 * for the USB mirror conflict probe, and the UDP banner's
 * .sav/.hdr field labels. The underlying
 * `luaport_save_mirror_eligibility_evaluate()` stays system-neutral.
 */

#include "gba_save_mirror_eligibility.h"

/* ---- bounded helpers (no stdlib) ------------------------------------ */
static void gsme_mem_zero(void *p, unsigned int n)
{
    unsigned char *b = (unsigned char *)p;
    for (unsigned int i = 0; i < n; i++) b[i] = 0;
}
static int gsme_native_eq(const char *a, const char *b)
{
    /* Bounded fixed-16 compare matching lpsme_id_eq16. */
    for (unsigned int i = 0; i < 16u; i++) if (a[i] != b[i]) return 0;
    return 1;
}
static void gsme_copy16(char *dst, const char *src)
{
    for (unsigned int i = 0; i < 16u; i++) dst[i] = src[i];
}

/* ---- FIX1: LGS1 companion ("gba_savehdr") ---------------------------
 * Transcribed from native/consumers/gba_m16c/adapters/gba/gba_savehdr.h
 * (lines 67-120). THE PINNED HEADER PERMITS RESTATEMENT (see its:
 * "the format is restated rather than shared"). We never include the
 * pinned source; we duplicate the bounded byte layout.
 *
 *     off  size  field
 *       0     4  magic 'L','G','S','1'
 *       4     2  version (LE) == 1
 *       6     2  save class     (GBA_SAVEHDR_CLS_* 1..5; 0 UNKNOWN is REFUSED)
 *       8     4  region bytes   (.sav region size)
 *      12     4  declared bytes
 *      16     4  ROM FNV
 *      20     4  payload FNV    (FNV-1a 32 over the .sav's region bytes)
 *      24     2  confidence     (recorded, never a gate)
 *      26     6  reserved, all zero
 *
 * Class-to-region map is restated from gba_savehdr.c (the pinned
 * writer's own table). */
#define GSME_HDR_BYTES          32u
#define GSME_HDR_VERSION         1u
#define GSME_HDR_MAGIC_0  'L'
#define GSME_HDR_MAGIC_1  'G'
#define GSME_HDR_MAGIC_2  'S'
#define GSME_HDR_MAGIC_3  '1'
#define GSME_CLS_UNKNOWN         0u
#define GSME_CLS_SRAM            1u
#define GSME_CLS_FLASH64         2u
#define GSME_CLS_FLASH128        3u
#define GSME_CLS_EEPROM512       4u
#define GSME_CLS_EEPROM8K        5u
#define GSME_CLS_MAX             5u

/* Deep-parse return codes -- each maps to one universal refusal reason */
#define GSME_HDR_OK              0
#define GSME_HDR_ESIZE          -1
#define GSME_HDR_EMAGIC         -2
#define GSME_HDR_EVERSION       -3
#define GSME_HDR_ERESERVED      -4
#define GSME_HDR_ECLASS         -5
#define GSME_HDR_EGEOM          -6

/* Class -> declared region bytes. MUST equal the pinned GBA writer's own
 * table, gba_savehdr_region_of() (native/consumers/gba_m16c/adapters/gba/
 * gba_savehdr.c:96-120): SRAM 32768, FLASH64 65536, FLASH128 131072, and
 * BOTH EEPROM classes 8192 (an EEPROM512 header is REQUIRED to declare the
 * full 8192-byte window; one declaring 512 is rejected by the writer's own
 * validator). UNKNOWN maps to 0 so a header claiming UNKNOWN yields ECLASS
 * before any size is trusted.
 * V1_C4 FIX S1 (Claude Opus 5.5, 2026-11-30): this table said FLASH64 =
 * 32768 and EEPROM512 = 512, so every real FLASH64 / EEPROM512 header (the
 * consoles write 65536 / 8192: checked against console-written headers in the
 * A6 and USB1 backups) failed the geometry check (EGEOM) and those saves were
 * never backed up, silently. */
static unsigned int gsme_region_of_class(unsigned int cls)
{
    switch (cls) {
    case GSME_CLS_SRAM:      return 32768u;
    case GSME_CLS_FLASH64:   return 65536u;
    case GSME_CLS_FLASH128:  return 131072u;
    case GSME_CLS_EEPROM512: return 8192u;     /* the full EEPROM window, as the writer declares */
    case GSME_CLS_EEPROM8K:  return 8192u;
    default:                 return 0u;
    }
}

static unsigned int gsme_get_u16_le(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8);
}
static unsigned int gsme_get_u32_le(const unsigned char *p)
{
    return (unsigned int)p[0]
         | ((unsigned int)p[1] << 8)
         | ((unsigned int)p[2] << 16)
         | ((unsigned int)p[3] << 24);
}

/* Parse the 32-byte LGS1 companion buffer. Fail-closed with one of the
 * GSME_HDR_E* codes on any invariant breach. */
static int gsme_hdr_parse(const unsigned char *raw, unsigned int n,
                          unsigned int *out_cls,
                          unsigned int *out_region,
                          unsigned int *out_declared,
                          unsigned int *out_rom_fnv,
                          unsigned int *out_pay_fnv)
{
    if (out_cls)      *out_cls      = 0;
    if (out_region)   *out_region   = 0;
    if (out_declared) *out_declared = 0;
    if (out_rom_fnv)  *out_rom_fnv  = 0;
    if (out_pay_fnv)  *out_pay_fnv  = 0;
    if (!raw)                     return GSME_HDR_ESIZE;
    if (n != GSME_HDR_BYTES)      return GSME_HDR_ESIZE;
    if (raw[0] != GSME_HDR_MAGIC_0 || raw[1] != GSME_HDR_MAGIC_1 ||
        raw[2] != GSME_HDR_MAGIC_2 || raw[3] != GSME_HDR_MAGIC_3) {
        return GSME_HDR_EMAGIC;
    }
    unsigned int ver = gsme_get_u16_le(raw + 4);
    if (ver != GSME_HDR_VERSION) return GSME_HDR_EVERSION;
    for (unsigned int i = 26u; i < 32u; i++) {
        if (raw[i] != 0) return GSME_HDR_ERESERVED;
    }
    unsigned int cls = gsme_get_u16_le(raw + 6);
    if (cls == GSME_CLS_UNKNOWN || cls > GSME_CLS_MAX) return GSME_HDR_ECLASS;
    unsigned int region   = gsme_get_u32_le(raw + 8);
    unsigned int declared = gsme_get_u32_le(raw + 12);
    unsigned int rom_fnv  = gsme_get_u32_le(raw + 16);
    unsigned int pay_fnv  = gsme_get_u32_le(raw + 20);
    unsigned int expected = gsme_region_of_class(cls);
    if (expected == 0 || region != expected) return GSME_HDR_EGEOM;
    /* declared is class-specific; we trust it blindly after the geometry
     * check -- gpSP's own writer sets it from the same table. Not a gate. */
    if (out_cls)      *out_cls      = cls;
    if (out_region)   *out_region   = region;
    if (out_declared) *out_declared = declared;
    if (out_rom_fnv)  *out_rom_fnv  = rom_fnv;
    if (out_pay_fnv)  *out_pay_fnv  = pay_fnv;
    return GSME_HDR_OK;
}

/* We re-run Phase-1 into a dedicated scratch inventory to prove the
 * identified row's fingerprints are stable at eligibility time. 64-entry
 * capacity matches the Phase-1 bound. BSS cost ~4.5 KiB. */
static luaport_gba_save_inventory_t s_revalidate_inv;

int luaport_gba_save_mirror_eligibility_run(
    void *G, void *D,
    const char *expected_native_id,
    const char *expected_universal_id,
    const luaport_gba_save_session_live_t         *live,
    const luaport_save_session_persist_observe_t  *persist,
    const luaport_gba_save_inventory_t            *after_inv,
    unsigned char *scratch, unsigned int scratch_bytes,
    luaport_gba_save_mirror_eligibility_t *out)
{
    if (!out) return LPSME_S_INPUT;
    gsme_mem_zero(out, sizeof(*out));
    if (!expected_native_id || !expected_universal_id ||
        !live || !persist || !after_inv ||
        !scratch || scratch_bytes < LUAPORT_SAVE_SCRATCH_MIN) {
        out->eligibility.status  = LPSME_S_INPUT;
        out->eligibility.verdict = LPSME_V_UNAVAILABLE;
        out->eligibility.reason  = LPSME_R_INPUT;
        return out->eligibility.status;
    }

    /* ---- 1. find identified row's after-side fingerprints from Phase 1 ---- */
    unsigned int after_primary_bytes  = 0;
    unsigned int after_primary_fnv32  = 0;
    int          after_companion_pr   = 0;
    unsigned int after_companion_fnv  = 0;
    int          identified_row_found = 0;

    if (after_inv->status == LPGI_OK) {
        for (unsigned int i = 0; i < after_inv->entry_count && i < LPGI_MAX_ENTRIES; i++) {
            const luaport_gba_save_entry_t *e = &after_inv->entries[i];
            if (gsme_native_eq(e->gba_id, expected_native_id)) {
                after_primary_bytes  = e->sv0_bytes;
                after_primary_fnv32  = e->sv0_fnv32;
                after_companion_pr   = e->sv0_hdr_present ? 1 : 0;
                after_companion_fnv  = e->sv0_hdr_fnv32;
                identified_row_found = 1;
                break;
            }
        }
    }

    /* ---- 2. REVALIDATE: re-run Phase 1 into a scratch inventory and
     * extract the identified row again. Compare against the row we just
     * found. This is the "source bytes stable at eligibility time"
     * probe. All reads are RO; Phase-1 never writes /savedata0. ---- */
    gsme_mem_zero(&s_revalidate_inv, sizeof(s_revalidate_inv));
    int rev_rc = luaport_gba_save_inventory(G, D,
                                            scratch, scratch_bytes,
                                            &s_revalidate_inv);
    out->revalidate_primary_ok     = 0;
    out->revalidate_primary_bytes  = 0;
    out->revalidate_primary_fnv32  = 0;
    out->revalidate_companion_ok   = 0;
    out->revalidate_companion_fnv32 = 0;
    int revalidate_attempted = (rev_rc == LPGI_OK);
    if (revalidate_attempted) {
        for (unsigned int i = 0; i < s_revalidate_inv.entry_count && i < LPGI_MAX_ENTRIES; i++) {
            const luaport_gba_save_entry_t *e = &s_revalidate_inv.entries[i];
            if (gsme_native_eq(e->gba_id, expected_native_id)) {
                out->revalidate_primary_ok     = e->sv0_sav_read_ok ? 1 : 0;
                out->revalidate_primary_bytes  = e->sv0_bytes;
                out->revalidate_primary_fnv32  = e->sv0_fnv32;
                out->revalidate_companion_ok   = (e->sv0_hdr_present && e->sv0_hdr_read_ok) ? 1 : 0;
                out->revalidate_companion_fnv32= e->sv0_hdr_fnv32;
                break;
            }
        }
    }

    /* ---- 3. PROBE USB MIRROR: existence-only (no chunked FNV at this
     * phase; the evaluator refuses on existence alone, which is the
     * conservative Phase 3C0 contract). The strict `luaport_save_exists`
     * accepts the "gba" system label; no reserved-label internals
     * needed. We stay entirely on RO paths. ---- */
    out->mirror_primary_exists   = 0;
    out->mirror_primary_bytes    = 0;
    out->mirror_companion_exists = 0;
    out->mirror_companion_bytes  = 0;

    /* Build a 17-char NUL-terminated universal_id so the strict
     * game_id validator (16 lower-hex) accepts it; the input is
     * 16 bytes exactly per the universal API contract. */
    char uid17[17];
    gsme_copy16(uid17, expected_universal_id);
    uid17[16] = 0;

    /* The probe uses the public universal save-storage API. If the save
     * subsystem cannot resolve its syscalls, both probes return 0 and
     * mirror_probe_ok remains 0 so the gate refuses explicitly. */
    unsigned int sz = 0;
    int ex_sav = luaport_save_exists(G, D, "gba", uid17, "battery.sav", &sz);
    unsigned int sz_hdr = 0;
    int ex_hdr = luaport_save_exists(G, D, "gba", uid17, "battery.hdr", &sz_hdr);
    /* luaport_save_exists returns 1 on hit, 0 on miss; it does not
     * distinguish "syscall refused" from "file absent". For Phase 3C0
     * this ambiguity is acceptable because the gate refuses on any
     * mirror hit AND the revalidation step above already requires the
     * save syscalls to resolve. So reaching here with revalidation OK
     * implies syscalls work; mirror_probe_ok mirrors that. */
    out->mirror_probe_ok = revalidate_attempted;
    if (ex_sav) { out->mirror_primary_exists = 1;   out->mirror_primary_bytes = sz; }
    if (ex_hdr) { out->mirror_companion_exists = 1; out->mirror_companion_bytes = sz_hdr; }

    /* ---- FIX1: deep LGS1 companion-marker verification ---- *
     * Slurp /savedata0/gba/<native_id>.hdr RO (32 bytes expected) and
     * parse the LGS1 fixed format. Cross-check:
     *   (a) parse() == GSME_HDR_OK                           -> parse_valid
     *   (b) hdr.region == revalidate_primary_bytes           -> length_match
     *   (c) hdr.pay_fnv == revalidate_primary_fnv32          -> checksum_match
     *
     * `revalidate_primary_fnv32` is Phase-1's FNV-1a 32 over the primary
     * save bytes (same seed + prime as gba_savehdr's), and
     * `revalidate_primary_bytes` is the measured byte count. The pinned
     * writer's payload_fnv field is defined as FNV-1a over the region
     * bytes, so a stable, non-torn pair makes those two equal.
     *
     * Only runs when the revalidation step above found the row; without
     * that, the primary-side values are zero and the deep check would
     * trivially fail -- we leave deep_attempted=0 so the universal
     * evaluator reports HDR_DEEP_UNAVAILABLE rather than an incidental
     * PAYLOAD_MISMATCH. */
    out->hdr_deep_attempted = 0;
    out->hdr_slurp_ok       = 0;
    out->hdr_slurp_bytes    = 0;
    out->hdr_parse_rc       = GSME_HDR_ESIZE;
    out->hdr_parse_valid    = 0;
    out->hdr_length_match   = 0;
    out->hdr_checksum_match = 0;
    if (revalidate_attempted && identified_row_found) {
        unsigned char hdr_buf[GSME_HDR_BYTES];
        for (unsigned i = 0; i < GSME_HDR_BYTES; i++) hdr_buf[i] = 0;
        unsigned int got = 0;
        int src = luaport_gba_savedata_hdr_slurp(G, D, expected_native_id,
                                                 hdr_buf, (u32)GSME_HDR_BYTES,
                                                 &got);
        out->hdr_deep_attempted = 1;
        out->hdr_slurp_ok       = (src == 0) ? 1 : 0;
        out->hdr_slurp_bytes    = got;
        if (src == 0 && got == GSME_HDR_BYTES) {
            int prc = gsme_hdr_parse(hdr_buf, got,
                                     &out->hdr_cls,
                                     &out->hdr_region,
                                     &out->hdr_declared,
                                     &out->hdr_rom_fnv,
                                     &out->hdr_pay_fnv);
            out->hdr_parse_rc    = prc;
            out->hdr_parse_valid = (prc == GSME_HDR_OK) ? 1 : 0;
            if (out->hdr_parse_valid) {
                out->hdr_length_match   = (out->hdr_region == out->revalidate_primary_bytes) ? 1 : 0;
                out->hdr_checksum_match = (out->hdr_pay_fnv == out->revalidate_primary_fnv32) ? 1 : 0;
            }
        } else {
            /* slurp refused -> parse_valid stays 0; parse_rc carries slurp code mapped
             * to GSME_HDR_ESIZE for consistency (short / refused == size failure). */
            out->hdr_parse_rc    = GSME_HDR_ESIZE;
            out->hdr_parse_valid = 0;
        }
    }

    /* ---- 4. BUILD UNIVERSAL INPUT ---- */
    luaport_save_mirror_eligibility_input_t in;
    gsme_mem_zero(&in, sizeof(in));
    in.system_id = LPGSME_SYSTEM_ID_GBA;
    gsme_copy16(in.expected_native_id,    expected_native_id);
    gsme_copy16(in.expected_universal_id, expected_universal_id);

    in.live_observation_complete = live->observation_complete;
    in.live_digest_changed       = live->digest_changed;
    in.live_wrote                = live->wrote_set;
    in.live_played               = live->played_set;
    in.live_silent               = live->silent_set;

    in.persist_status             = persist->status;
    in.persist_verdict            = persist->verdict;
    in.persist_snapshot_valid     = persist->snapshot_valid;
    in.persist_session_match      = persist->session_match;
    in.persist_before_count       = persist->before_count;
    in.persist_after_count        = persist->after_count;
    in.persist_changed_count      = persist->changed_count;
    in.persist_new_count          = persist->new_count;
    in.persist_removed_count      = persist->removed_count;
    in.persist_unchanged_count    = persist->unchanged_count;
    in.persist_ambiguous          = persist->ambiguous_count;
    in.persist_identified_class   = persist->identified_classification;
    gsme_copy16(in.persist_identified_native_id,    persist->identified_native_id);
    gsme_copy16(in.persist_identified_universal_id, persist->identified_universal_id);

    in.after_primary_bytes     = after_primary_bytes;
    in.after_primary_fnv32     = after_primary_fnv32;
    in.after_companion_present = after_companion_pr;
    in.after_companion_fnv32   = after_companion_fnv;

    in.inventory_available        = (after_inv->status == LPGI_OK) ? 1 : 0;
    in.inventory_truncated        = after_inv->truncated;
    in.inventory_entry_count      = after_inv->entry_count;
    in.inventory_sav_read_failures= after_inv->sv0_sav_read_fail;
    in.inventory_hdr_read_failures= after_inv->sv0_hdr_read_fail;

    in.revalidate_attempted         = revalidate_attempted && identified_row_found;
    in.revalidate_primary_ok        = out->revalidate_primary_ok;
    in.revalidate_primary_bytes     = out->revalidate_primary_bytes;
    in.revalidate_primary_fnv32     = out->revalidate_primary_fnv32;
    in.revalidate_companion_ok      = out->revalidate_companion_ok;
    in.revalidate_companion_bytes   = 0;                /* Phase-1 doesn't expose hdr size */
    in.revalidate_companion_fnv32   = out->revalidate_companion_fnv32;

    in.mirror_probe_attempted = 1;
    in.mirror_probe_ok        = out->mirror_probe_ok;
    in.mirror_primary_exists  = out->mirror_primary_exists;
    in.mirror_primary_bytes   = out->mirror_primary_bytes;
    in.mirror_primary_fnv32   = 0;      /* existence-only probe at Phase 3C0 */
    in.mirror_companion_exists= out->mirror_companion_exists;
    in.mirror_companion_bytes = out->mirror_companion_bytes;
    in.mirror_companion_fnv32 = 0;

    /* FIX1: deep companion parse results */
    in.hdr_deep_attempted            = out->hdr_deep_attempted;
    in.hdr_parse_valid               = out->hdr_parse_valid;
    in.hdr_payload_length_match      = out->hdr_length_match;
    in.hdr_payload_checksum_match    = out->hdr_checksum_match;
    in.hdr_bytes                     = out->hdr_slurp_bytes;      /* actual byte count; 0 on slurp failure */
    in.hdr_parse_rc                  = out->hdr_parse_rc;
    in.hdr_measured_sav_fnv32        = out->revalidate_primary_fnv32;
    in.hdr_embedded_pay_fnv32        = out->hdr_pay_fnv;
    in.hdr_embedded_region           = out->hdr_region;
    in.hdr_class                     = out->hdr_cls;

    /* Phase 3C1: strong ROM identity binding.
     * Derive the expected ROM FNV from the native_id's 8-hex suffix.
     * The pinned writer builds gs_id[0..3] = 4-char game code, gs_id[4]
     * = '_', gs_id[5..12] = gs_rom_hash as 8-hex upper-nibble-first. We
     * reverse the exact construction (gba_save.c:370-377). An invalid
     * native_id shape leaves rom_identity_attempted=0 so the universal
     * gate refuses ROM_IDENTITY_UNAVAILABLE rather than accepts. */
    in.rom_identity_attempted = 0;
    in.rom_identity_match     = 0;
    in.expected_rom_fnv32     = 0;
    in.observed_rom_fnv32     = out->hdr_rom_fnv;       /* from LGS1 offset 16 */
    if (out->hdr_parse_valid && expected_native_id[4] == '_') {
        unsigned int derived = 0;
        int ok_hex = 1;
        for (unsigned int i = 5; i < 13; i++) {
            char c = expected_native_id[i];
            unsigned int d;
            if      (c >= '0' && c <= '9') d = (unsigned int)(c - '0');
            else if (c >= 'a' && c <= 'f') d = (unsigned int)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') d = (unsigned int)(c - 'A' + 10);
            else { ok_hex = 0; break; }
            derived = (derived << 4) | d;
        }
        if (ok_hex) {
            in.rom_identity_attempted = 1;
            in.expected_rom_fnv32     = derived;
            in.rom_identity_match     = (derived == out->hdr_rom_fnv) ? 1 : 0;
        }
    }

    /* ---- 5. EVALUATE ---- */
    (void)luaport_save_mirror_eligibility_evaluate(&in, &out->eligibility);

    /* Mirror a few adapter-side observations into the eligibility
     * record so the banner can print them from one struct. */
    out->eligibility.revalidate_ok_primary   = out->revalidate_primary_ok;
    out->eligibility.revalidate_ok_companion = out->revalidate_companion_ok;
    out->eligibility.mirror_sav_exists       = out->mirror_primary_exists;
    out->eligibility.mirror_hdr_exists       = out->mirror_companion_exists;

    return out->eligibility.status;
}
/* V1_C4 BEGIN (S4) -- at the end of the file, so a build without S4 compiles exactly the S1 object */
#if defined(GUIREV2_V1C4_S4) && GUIREV2_V1C4_S4
/* V1_C4 S4: the first-copy check (save_first_copy.c) uses THIS parser and its S1-fixed region table: one parser, one
 * table, so the two GBA backup paths can never disagree about what a valid LGS1 header is. 0 = valid. */
int luaport_gba_lgs1_parse(const unsigned char *raw, unsigned int n, unsigned int *cls, unsigned int *region,
                           unsigned int *rom_fnv, unsigned int *pay_fnv)
{
    return gsme_hdr_parse(raw, n, cls, region, (unsigned int *)0, rom_fnv, pay_fnv);
}
#endif
/* V1_C4 END */
