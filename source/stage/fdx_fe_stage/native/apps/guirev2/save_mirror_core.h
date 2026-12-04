#ifndef LUAPORT_SAVE_MIRROR_CORE_H
#define LUAPORT_SAVE_MIRROR_CORE_H

/* LUAp0rt U1 (2026-11-23) -- universal two-slot USB save-mirror core.
 *
 * ONE shared writer for creating AND updating a mirror of any consumer's save, built only on the hardware-proven
 * save_storage pipeline (staging -> read-back -> verified .bak -> exclusive final -> .ok commit sentinel). It knows no
 * emulator: an adapter (gba_save_mirror_adapter.c today; SNES later) supplies the identity and the member bytes, and
 * has already done its own format validation (GBA: LGS1 header, ROM identity, source revalidation).
 *
 * STORAGE: two slots per game, in separate directories so an update never rewrites the newest slot's directory:
 *     slot A  /luaport_usb/saves/<sys>/<uid>/     (where every earlier mirror lives; a v1 manifest there = sequence 0)
 *     slot B  /luaport_usb/saves/<sys>2/<uid>/
 *   Each slot holds the members (e.g. battery.sav + battery.hdr, or battery.srm) and pair.manifest, each with its .ok.
 *
 * MANIFEST v2 (160 bytes, little-endian):
 *     0 magic 'LPPM' | 4 version u16 = 2 | 6 flags u16 = 0 | 8 system_id | 12 slot (0 A, 1 B) | 16 sequence u64 >= 1
 *    24 generation u64 != 0 | 32 native_id[16] | 48 universal_id[16] | 64 member_count (1..2) | 68 reserved 0
 *    72 member[0] = name[16] + bytes + fnv32 + reserved[8] = 0 | 104 member[1] (zero when member_count == 1)
 *   136 policy_epoch | 140 reserved[12] = 0 | 152 body_fnv32 over bytes 0..152 | 156 footer 'LPME'
 *   A v1 manifest (128 B, save_pair_publish.h) is accepted ONLY in slot A, as sequence 0 (the pre-U1 mirrors).
 *
 * SLOT VALID iff: manifest final + its .ok (LPCT, size and FNV equal to the manifest bytes) | parse OK | slot field
 *   equals the directory | system_id, universal_id, native_id, member_count, member names equal the request | every
 *   member final exists, its size and FNV equal the manifest record, and its .ok (LPCT) records the same size + FNV.
 * CLASSIFIER: any present manifest of ANOTHER identity -> FOREIGN | both slots valid with equal sequence -> AMBIGUOUS |
 *   at least one valid -> VALID (newest = higher sequence) | none valid but some slot holds a committed manifest
 *   sentinel (.ok with LPCT magic) -> DAMAGED | otherwise -> NONE (no mirror, or only uncommitted debris).
 * COMMIT: NONE -> write slot A, sequence 1 | VALID -> write the OTHER slot, sequence newest + 1 | anything else ->
 *   refuse. Members first, manifest LAST, then re-classify: the result must be VALID with the target as newest and
 *   its members equal to the request. The newest valid slot is never opened for writing; nothing is ever unlinked by
 *   this module; there is no automatic retry and no repair of a committed generation. */

#ifdef LUAPORT_SAVE_HOSTED
#  include "tools/save_harness_shim.h"
#else
#  include "../../../../LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/core.h"
#endif
#include "save_mirror_policy.h"

#define LPMC_MAX_MEMBERS        2u
#define LPMC_NAME_LEN          16u
#define LPMC_ID_LEN            16u
#define LPMC_V2_BYTES         160u
#define LPMC_V1_BYTES         128u
#define LPMC_MANIFEST_NAME    "pair.manifest"

/* classifier states */
#define LPMC_S_NONE             0
#define LPMC_S_VALID            1
#define LPMC_S_AMBIGUOUS        2
#define LPMC_S_DAMAGED          3
#define LPMC_S_FOREIGN          4
#define LPMC_S_INPUT            5

/* per-slot reasons (0 = valid) */
#define LPMC_R_VALID            0
#define LPMC_R_ABSENT           1   /* no manifest final and no member final */
#define LPMC_R_NO_MANIFEST      2   /* members without a manifest final */
#define LPMC_R_MANIFEST_READ    3
#define LPMC_R_MANIFEST_OK      4   /* manifest .ok missing or not matching the manifest bytes */
#define LPMC_R_MANIFEST_FORMAT  5   /* size / magic / version / reserved / FNV / footer / v1 outside slot A */
#define LPMC_R_SLOT_FIELD       6
#define LPMC_R_IDENTITY         7   /* another game's or system's manifest */
#define LPMC_R_MEMBER_SET       8   /* member count or names differ from the adapter's set */
#define LPMC_R_MEMBER_READ      9
#define LPMC_R_MEMBER_DATA     10   /* size or FNV differ from the manifest record */
#define LPMC_R_MEMBER_OK       11   /* member .ok missing or not matching */

/* commit outcomes */
#define LPMC_OK                 0
#define LPMC_SKIP_UNCHANGED     1
#define LPMC_REFUSE_INPUT      -1
#define LPMC_REFUSE_POLICY     -2
#define LPMC_REFUSE_STATE      -3   /* AMBIGUOUS / DAMAGED / FOREIGN / unreadable */
#define LPMC_REFUSE_SEQUENCE   -4
#define LPMC_REFUSE_WRITE      -5   /* a member write failed (save_storage status in member_status[]) */
#define LPMC_REFUSE_MANIFEST   -6   /* the manifest write failed */
#define LPMC_REFUSE_VERIFY     -7   /* re-classification after the write did not show the new generation */

#define LPMC_OP_NONE            0
#define LPMC_OP_NEW             1
#define LPMC_OP_UPDATE          2

typedef struct {
    const char          *name;      /* member file name, e.g. "battery.sav" (adapter-defined, <= 15 chars) */
    const unsigned char *data;
    u32                  size;
} lpmc_member_t;

typedef struct {
    const char   *system;           /* slot-A label, 2..7 lowercase alnum (slot B appends '2') */
    u32           system_id;        /* 0 GBA, 1 SNES, ... */
    const char   *universal_id;     /* exactly 16 lowercase hex, NUL-terminated */
    const char   *native_id;        /* 1..15 chars, NUL-terminated */
    u32           member_count;     /* 1..LPMC_MAX_MEMBERS */
    lpmc_member_t members[LPMC_MAX_MEMBERS];
} lpmc_request_t;

typedef struct {
    int  reason;                    /* LPMC_R_* */
    int  committed;                 /* the manifest .ok exists and carries the LPCT magic */
    u32  version;                   /* 1 or 2 when the manifest parsed */
    u64  sequence;
    u64  generation;
    u32  bytes[LPMC_MAX_MEMBERS];
    u32  fnv[LPMC_MAX_MEMBERS];
} lpmc_slot_t;

typedef struct {
    int         state;              /* LPMC_S_* */
    int         newest;             /* 0 = A, 1 = B, -1 = none */
    u64         newest_sequence;
    lpmc_slot_t slot[2];
} lpmc_state_t;

typedef struct {
    int          status;            /* LPMC_OK / LPMC_SKIP_UNCHANGED / LPMC_REFUSE_* */
    int          op;                /* LPMC_OP_* */
    int          target;            /* 0 = A, 1 = B, -1 = none */
    u64          sequence;
    u64          generation;
    int          member_status[LPMC_MAX_MEMBERS];   /* save_storage LPS_* per member write (0 = not run or OK) */
    int          manifest_status;
    u32          bytes[LPMC_MAX_MEMBERS];
    u32          fnv[LPMC_MAX_MEMBERS];
    lpmc_state_t before;
    lpmc_state_t after;
} lpmc_result_t;

u32  lpmc_fnv32(const unsigned char *p, u32 n);
/* Pure RAM v2 codec. serialize writes exactly LPMC_V2_BYTES. parse refuses anything not byte-exact. */
int  lpmc_manifest_v2_write(unsigned char out[LPMC_V2_BYTES], const lpmc_request_t *req, u32 slot, u64 sequence,
                            u64 generation, u32 policy_epoch, const u32 *bytes, const u32 *fnv);
/* Read-only classification of both slots for `req` (member data in req is not used here). */
int  lpmc_classify(void *G, void *D, const lpmc_request_t *req,
                   unsigned char *scratch, u32 scratch_bytes, lpmc_state_t *out);
/* Create (state NONE) or update (state VALID) the mirror, if `policy` allows that operation for this game. */
int  lpmc_commit(void *G, void *D, const lpmc_request_t *req, const lpmp_policy_t *policy, u64 nonce,
                 unsigned char *scratch, u32 scratch_bytes, lpmc_result_t *out);
const char *lpmc_state_name(int s);
const char *lpmc_status_name(int s);

#endif
