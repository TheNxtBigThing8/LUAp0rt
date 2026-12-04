#ifndef LUAPORT_SAVE_MIRROR_POLICY_H
#define LUAPORT_SAVE_MIRROR_POLICY_H

/* LUAp0rt U1 (2026-11-23) -- universal operator policy for USB save mirroring (replaces the single-use, single-
 * cartridge acknowledgement in MIRROR_CORE builds). The firmware carries NO game id: what may be mirrored is DATA,
 * written only by the PC side and only READ here, through the hardware-proven reserved-label reader:
 *     /luaport_usb/saves/_mpolicy/0000000000000000/policy.bin
 * Absent, unreadable, wrong size, bad magic / version / FNV / footer, non-zero reserved bytes or an invalid field all
 * mean OFF (fail-closed). Record (128 bytes, little-endian):
 *     0 magic 'LPMP' | 4 version u16 = 1 | 6 flags u16 = 0 | 8 mode (bit0 NEW, bit1 UPDATE; nothing else)
 *    12 systems bitmask (bit = system_id) | 16 epoch u32 >= 1 | 20 allow_count 0..4 (0 = every game of an allowed system)
 *    24 allow[4][16] universal ids (16 lowercase hex each; unused entries zero) | 88 reserved[32] = 0
 *   120 body_fnv32 over bytes 0..120 | 124 footer 'LPMQ' */

#ifdef LUAPORT_SAVE_HOSTED
#  include "tools/save_harness_shim.h"
#else
#  include "../../../../LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/core.h"
#endif

#define LPMP_BYTES          128u
#define LPMP_MAX_ALLOW        4u
#define LPMP_MODE_NEW       0x1u
#define LPMP_MODE_UPDATE    0x2u
#define LPMP_LABEL          "_mpolicy"
#define LPMP_GAME_ID        "0000000000000000"
#define LPMP_NAME           "policy.bin"

#define LPMP_OK              0
#define LPMP_ABSENT          1
#define LPMP_READ_ERROR      2
#define LPMP_BAD_SIZE        3
#define LPMP_BAD_MAGIC       4
#define LPMP_BAD_VERSION     5
#define LPMP_BAD_FNV         6
#define LPMP_BAD_FOOTER      7
#define LPMP_BAD_RESERVED    8
#define LPMP_BAD_FIELD       9

typedef struct {
    int  status;                         /* LPMP_*; anything but LPMP_OK means OFF */
    u32  mode;
    u32  systems;
    u32  epoch;
    u32  allow_count;
    char allow[LPMP_MAX_ALLOW][17];
} lpmp_policy_t;

/* Pure parse of a 128-byte record. */
int  lpmp_parse(const unsigned char *buf, u32 n, lpmp_policy_t *out);
/* Read + parse the policy file (read-only). */
int  lpmp_read(void *G, void *D, lpmp_policy_t *out);
/* 1 iff the policy is valid and allows `op_bit` (LPMP_MODE_*) for this system and game. */
int  lpmp_allows(const lpmp_policy_t *p, u32 system_id, const char *universal_id, u32 op_bit);
const char *lpmp_status_name(int s);

#endif
