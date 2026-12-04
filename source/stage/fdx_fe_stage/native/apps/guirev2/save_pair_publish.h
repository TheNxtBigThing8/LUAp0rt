#ifndef LUAPORT_SAVE_PAIR_PUBLISH_H
#define LUAPORT_SAVE_PAIR_PUBLISH_H

/* LUAp0rt Phase 3C2 — universal save-pair publication + validation.
 *
 * SCOPE:
 *   Orchestrate two member-file writes + one pair-manifest write via
 *   the ALREADY-HW-QUALIFIED universal save_storage reserved-label
 *   pipeline (`luaport_save_write_reserved`). Produce, verify, and
 *   recover from a complete pair under a disposable fixture subtree:
 *       /luaport_usb/saves/_mirror_selftest/<16-hex-nonce>/
 *
 *   The selftest proves fail-closed behaviour across every interruption
 *   / corruption scenario the Phase 3C2 directive lists without crashing
 *   or power-cycling the PS5. All writes go through the universal
 *   pipeline; nothing bypasses `save_storage`.
 *
 * SAFETY CONTRACT:
 *   - Never writes outside `/luaport_usb/saves/_mirror_selftest/<gid>/`.
 *   - Never touches `/savedata0/gba/*` or `/luaport_usb/saves/gba/*`.
 *   - Never touches real cartridge saves. All member data is synthetic,
 *     generated from the nonce.
 *   - On selftest completion (success OR failure), every disposable
 *     file this call created is unlinked.
 *   - `real_mirror_enabled` is NOT set anywhere in this module; this is
 *     an observational selftest of the publication CONTRACT, not a real
 *     mirror writer.
 *
 * MANIFEST FORMAT (universal, system-neutral, bounded 128 bytes):
 *
 *   off  size  field
 *     0   4    magic         'LPPM' little-endian (0x4D50504C)
 *     4   2    format_version (LE u16) = 1
 *     6   2    flags         reserved 0
 *     8   4    system_id     (0 = GBA, future adapters pick next free u32)
 *    12   16   native_id     NUL-padded ASCII
 *    28   16   universal_id  NUL-padded ASCII (typically 16 hex)
 *    44   8    generation_id u64 LE — binds this manifest to this publish round
 *    52   4    member_count  u32 LE (1 or 2; Phase 3C2 scope = 2 for GBA)
 *    56   32   member[0]     name[16] (NUL-pad) + bytes(u32) + fnv32(u32) + reserved[8]
 *    88   32   member[1]     same layout
 *   120   4    body_fnv32    FNV-1a 32 over bytes 0..120
 *   124   4    footer_sentinel 'LPME' little-endian (0x454D504C)
 *
 *   Total = 128 bytes, fixed. Unused member slot (member_count == 1) is
 *   zero-filled; parser enforces that reserved bytes are zero.
 *
 * SCOPE LIMITATION (stated explicitly, per directive):
 *   Phase 3C2's manifest supports EXACTLY 2 members. A future SNES or
 *   GameCube adapter with a different member count will extend the
 *   format via a bumped format_version; this version is deliberately
 *   not generalised for member counts > 2.
 */

#include "save_storage.h"

#ifndef LPSPP_MAX_MEMBERS
#  define LPSPP_MAX_MEMBERS        2u
#endif
#define LPSPP_MEMBER_NAME_LEN      16u
#define LPSPP_MEMBER_RECORD_BYTES  32u
#define LPSPP_MANIFEST_BYTES       128u
#define LPSPP_NATIVE_ID_LEN        16u
#define LPSPP_UNIVERSAL_ID_LEN     16u

#define LPSPP_MAGIC             0x4D50504Cu  /* 'LPPM' LE */
#define LPSPP_FOOTER_SENTINEL   0x454D504Cu  /* 'LPME' LE */
#define LPSPP_FORMAT_VERSION    1u

#define LPSPP_SYSTEM_LABEL      "_mirror_selftest"
#define LPSPP_MANIFEST_NAME     "pair.manifest"

/* Scratch requirement = save_storage scratch min + bounded manifest + 2 member buffers. */
#define LPSPP_SCRATCH_MIN       8192u

/* Per-member synthetic size. Sav/hdr sizes the selftest actually writes;
 * bounded by the save_storage size limit. Kept small to minimize I/O
 * on-device. */
#define LPSPP_SELFTEST_SAV_BYTES  512u
#define LPSPP_SELFTEST_HDR_BYTES   32u

/* ----- result codes --------------------------------------------------- */
#define LPSPP_OK                        0
#define LPSPP_E_INPUT                  -1
#define LPSPP_E_UNAVAILABLE            -2
#define LPSPP_E_WRITE_MEMBER0          -3
#define LPSPP_E_WRITE_MEMBER1          -4
#define LPSPP_E_WRITE_MANIFEST         -5
#define LPSPP_E_READ_MEMBER            -6
#define LPSPP_E_READ_MANIFEST          -7
#define LPSPP_E_MANIFEST_SIZE          -8
#define LPSPP_E_MANIFEST_MAGIC         -9
#define LPSPP_E_MANIFEST_VERSION      -10
#define LPSPP_E_MANIFEST_RESERVED     -11
#define LPSPP_E_MANIFEST_FNV          -12
#define LPSPP_E_MANIFEST_SENTINEL     -13
#define LPSPP_E_MEMBER_COUNT          -14
#define LPSPP_E_MEMBER_SIZE           -15
#define LPSPP_E_MEMBER_FNV            -16
#define LPSPP_E_IDENTITY_NATIVE       -17
#define LPSPP_E_IDENTITY_UNIVERSAL    -18
#define LPSPP_E_GENERATION            -19
#define LPSPP_E_CLEANUP               -20

/* ----- descriptor passed to publish + validate ------------------------ */
typedef struct {
    char   name[LPSPP_MEMBER_NAME_LEN]; /* e.g. "battery.sav" */
    unsigned int bytes;
    unsigned int fnv32;
} luaport_save_pair_member_t;

typedef struct {
    unsigned int system_id;
    char native_id   [LPSPP_NATIVE_ID_LEN];
    char universal_id[LPSPP_UNIVERSAL_ID_LEN];
    unsigned long long generation_id;
    unsigned int member_count;
    luaport_save_pair_member_t members[LPSPP_MAX_MEMBERS];
} luaport_save_pair_descriptor_t;

/* ----- validate result ------------------------------------------------ */
typedef struct {
    int    status;                    /* LPSPP_* */
    int    manifest_present;
    int    manifest_parse_valid;
    int    members_verified;          /* 0..LPSPP_MAX_MEMBERS */
    int    identity_match;
    int    generation_match;
    int    pair_valid;                /* 1 iff every gate passes */
    luaport_save_pair_descriptor_t parsed_manifest;
} luaport_save_pair_validate_t;

/* ----- selftest result (13 scenarios per directive) ------------------- */
#define LPSPP_SELFTEST_SCENARIO_COUNT  13u

typedef struct {
    int    overall_status;
    unsigned int scenarios_run;
    unsigned int scenarios_pass;
    int    scenario_status[LPSPP_SELFTEST_SCENARIO_COUNT];   /* 0 = PASS, else negative */
    /* Named convenience flags (each 0 or 1, 1 = pass) */
    unsigned int s1_valid_publish;
    unsigned int s2_interrupt_before_member0;
    unsigned int s3_interrupt_after_member0;
    unsigned int s4_interrupt_during_member1;
    unsigned int s5_interrupt_after_members_before_manifest;
    unsigned int s6_interrupt_during_manifest;
    unsigned int s7_corrupted_manifest;
    unsigned int s8_generation_mismatch;
    unsigned int s9_corrupt_member0;
    unsigned int s10_corrupt_member1;
    unsigned int s11_identity_mismatch;
    unsigned int s12_idempotent_validate;
    unsigned int s13_cleanup;
    char   fixture_prefix[LUAPORT_SAVE_PATH_MAX];  /* "/luaport_usb/saves/_mirror_selftest/<gid>/" */
} luaport_save_pair_selftest_t;

/* ---------------- pure RAM manifest serialize + parse ---------------- *
 * Serialize fills exactly LPSPP_MANIFEST_BYTES bytes into `buf[cap]`.
 * Parse enforces size + magic + version + reserved + body_fnv + footer,
 * then unpacks into `out`. */
int luaport_save_pair_manifest_serialize(
    const luaport_save_pair_descriptor_t *desc,
    unsigned char *buf, unsigned int cap, unsigned int *out_bytes);

int luaport_save_pair_manifest_parse(
    const unsigned char *buf, unsigned int bytes,
    luaport_save_pair_descriptor_t *out);

/* ---------------- step APIs (each uses the universal pipeline) ------- */
int luaport_save_pair_write_member(
    void *G, void *D,
    const char *fixture_game_id,          /* 16-hex nonce */
    const luaport_save_pair_member_t *member,
    const unsigned char *data, unsigned int bytes,
    unsigned char *scratch, unsigned int scratch_bytes,
    unsigned long long nonce);

int luaport_save_pair_write_manifest(
    void *G, void *D,
    const char *fixture_game_id,
    const luaport_save_pair_descriptor_t *desc,
    unsigned char *scratch, unsigned int scratch_bytes,
    unsigned long long nonce);

/* Validate reads the manifest + both members RO. On every gate a
 * distinct LPSPP_E_* is returned; `out->pair_valid` is set iff every
 * gate passes AND the caller's expected identity/generation match the
 * parsed manifest (passing zero expected_generation_id disables the
 * generation check).
 *
 * `expected_universal_id` and `expected_native_id` may be passed as
 * all-zero to disable identity matching (useful for re-validating a
 * manifest without knowing its identity in advance).
 *
 * FIX1 — strict member-count enforcement. `required_member_count` of 0
 * accepts any legal count (1..LPSPP_MAX_MEMBERS). A non-zero value is
 * enforced bit-exactly: a manifest whose member_count disagrees is
 * refused LPSPP_E_MEMBER_COUNT before any member is read. GBA MUST
 * pass 2 — a one-member GBA manifest can never be treated as a complete
 * .sav+.hdr pair. */
int luaport_save_pair_validate(
    void *G, void *D,
    const char *fixture_game_id,
    const char *expected_native_id,
    const char *expected_universal_id,
    unsigned long long expected_generation_id,
    unsigned int required_member_count,
    unsigned char *scratch, unsigned int scratch_bytes,
    luaport_save_pair_validate_t *out);

/* Unlink every file this module may have created under
 * /luaport_usb/saves/_mirror_selftest/<fixture_game_id>/ (member finals
 * + their .bak + their .ok + manifest final + its .bak + its .ok), then
 * rmdir the subtree (bounded, refuses non-empty). Safe to call on a
 * non-existent fixture; LPSPP_OK on nothing-to-do. */
int luaport_save_pair_cleanup(
    void *G, void *D,
    const char *fixture_game_id,
    unsigned char *scratch, unsigned int scratch_bytes);

/* ---------------- 13-scenario end-to-end selftest -------------------- */
int luaport_save_pair_publish_selftest(
    void *G, void *D,
    unsigned long long nonce,
    unsigned char *scratch, unsigned int scratch_bytes,
    luaport_save_pair_selftest_t *out);

#endif /* LUAPORT_SAVE_PAIR_PUBLISH_H */
