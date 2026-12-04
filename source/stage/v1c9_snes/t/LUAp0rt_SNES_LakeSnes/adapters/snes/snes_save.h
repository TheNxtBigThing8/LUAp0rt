/* LUAp0rt SNES -- adapters/snes/snes_save.h
 *
 * Battery-backed cartridge RAM persistence. The SNES adapter owns everything
 * SNES: whether the cartridge has battery RAM (from the core), the bytes
 * (snes_saveBattery / snes_loadBattery through snes_core.h), the dirty and
 * flush policy, and the stable save identity. LUAp0rt persists opaque bytes
 * through its generic services only: the shim's FILE API for the read, and
 * runtime/savedata.h's write window (begin_write / mkdir / end_write) for the
 * commit. No PS5 name, no hardcoded donor path and no network file service here.
 *
 * IDENTITY. FNV-1a 32 of the cartridge FILE bytes (snes_rom.h computes it),
 * rendered as 8 hex digits: /savedata0/snes/<8hex>.srm. Content-derived, so a
 * renamed file keeps its save and two different dumps never collide.
 *
 * FLUSH POINTS. The core raises batteryDirty on every SRAM write. This adapter
 * samples and clears that flag once per frame; a save becomes PENDING on the
 * first dirty frame and is committed either (a) at the session boundary
 * (return to picker), or (b) after SNES_SAVE_SETTLE_FRAMES consecutive frames
 * with no further SRAM write -- games that write SRAM continuously (some use
 * it as work RAM) therefore commit only at the boundary, and games that write
 * at a save point commit a few seconds later. Each commit costs a savedata
 * remount, which is why it is not done per frame. */
#ifndef LUAPORT_SNES_SAVE_H
#define LUAPORT_SNES_SAVE_H

#include "snes_core.h"

#define SNES_SAVE_DIR           "/savedata0/snes"
#define SNES_SAVE_PATH_MAX      48u
#define SNES_SAVE_SETTLE_FRAMES 300u      /* 5 s at 60 fps */

#define SNES_SAVE_OK          0
#define SNES_SAVE_NOBATTERY   1    /* cartridge has no battery RAM: nothing to do */
#define SNES_SAVE_NOFILE      2    /* no prior save on disk (first run)           */
#define SNES_SAVE_NOTPENDING  3    /* commit asked, nothing dirty                 */
#define SNES_SAVE_ESIZE      -1    /* file size != core battery size              */
#define SNES_SAVE_ELOAD      -2    /* core refused the bytes                      */
#define SNES_SAVE_EOPEN      -3    /* fopen failed inside the write window        */
#define SNES_SAVE_EWINDOW    -4    /* plat_savedata_begin_write refused           */
#define SNES_SAVE_EMKDIR     -5    /* plat_savedata_mkdir refused                 */
#define SNES_SAVE_EWRITE     -6    /* short fwrite                                */
#define SNES_SAVE_ERESTORE   -7    /* committed, but the read-only mount did NOT
                                      come back -- the serious one              */
#define SNES_SAVE_EEND       -8    /* end_write failed some other way             */
#define SNES_SAVE_EREAD      -9    /* short fread                                 */

struct snes_save_state {
    char     path[SNES_SAVE_PATH_MAX];
    unsigned identity;        /* FNV of the ROM file                          */
    unsigned ram_size;        /* core battery size; 0 = not battery backed    */
    int      restore_rc;      /* last snes_save_restore result                */
    unsigned restored_bytes;
    int      commit_rc;       /* last snes_save_commit result                 */
    unsigned committed_bytes; /* bytes written by the last successful commit  */
    unsigned commits;         /* successful commits this session              */
    unsigned dirty_frames;    /* frames on which the core reported a write    */
    unsigned pending;         /* 1: bytes changed since the last commit       */
    unsigned quiet_frames;    /* frames since the last observed write         */
    int      begin_rc, mkdir_rc, end_rc;   /* raw savedata layer returns      */
};

/* Bind the state to the loaded cartridge: derives the path from `identity`
 * and reads the battery size from the core. Returns 1 when the cartridge is
 * battery backed, 0 otherwise. Must be called after snes_core_load(). */
int snes_save_bind(struct snes_save_state *st, Snes *s, unsigned identity);

/* Restore a prior save. `scratch` must hold SNES_BATTERY_MAX bytes. Reads
 * through the read-only /savedata0 mount (no write window). Returns
 * SNES_SAVE_OK, SNES_SAVE_NOBATTERY, SNES_SAVE_NOFILE or a negative code. */
int snes_save_restore(struct snes_save_state *st, Snes *s, unsigned char *scratch);

/* Once per frame. Samples and clears the core's dirty flag, maintains the
 * pending/quiet accounting. Returns 1 on the frame a settle-flush is due. */
int snes_save_observe(struct snes_save_state *st, Snes *s);

/* Commit the current battery bytes if pending. Opens the write window, writes
 * the whole image, closes the window (which is what commits). Returns
 * SNES_SAVE_OK, SNES_SAVE_NOBATTERY, SNES_SAVE_NOTPENDING or a negative code.
 * On SNES_SAVE_OK, pending is cleared. */
int snes_save_commit(struct snes_save_state *st, Snes *s, unsigned char *scratch);

const char *snes_save_rcname(int rc);

#endif
