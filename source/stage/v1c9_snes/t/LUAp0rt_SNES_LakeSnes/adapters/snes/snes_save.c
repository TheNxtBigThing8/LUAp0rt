/* LUAp0rt SNES -- adapters/snes/snes_save.c  (see snes_save.h)
 *
 * Generic services used: fopen/fread/fwrite/fflush/fclose (runtime/shim.c)
 * and plat_savedata_begin_write/mkdir/end_write (runtime/savedata.c). The
 * "wb" creation inside an open write window is the path the frozen GBA
 * consumer's save writer proved on hardware. */
#include <stdio.h>

#include "savedata.h"
#include "snes_save.h"

static void put_hex8(char *dst, unsigned v)
{
    static const char hexd[] = "0123456789abcdef";
    int i;
    for (i = 7; i >= 0; i--) { dst[i] = hexd[v & 0xFu]; v >>= 4; }
}

static void build_path(struct snes_save_state *st)
{
    const char *dir = SNES_SAVE_DIR;
    unsigned p = 0;
    while (dir[p]) { st->path[p] = dir[p]; p++; }
    st->path[p++] = '/';
    put_hex8(st->path + p, st->identity);
    p += 8;
    st->path[p++] = '.'; st->path[p++] = 's'; st->path[p++] = 'r'; st->path[p++] = 'm';
    st->path[p] = '\0';
}

int snes_save_bind(struct snes_save_state *st, Snes *s, unsigned identity)
{
    unsigned i;
    if (!st) return 0;
    for (i = 0; i < SNES_SAVE_PATH_MAX; i++) st->path[i] = '\0';
    st->identity = identity;
    st->ram_size = s ? snes_core_ram_size(s) : 0u;
    if (st->ram_size > SNES_BATTERY_MAX) st->ram_size = SNES_BATTERY_MAX;
    st->restore_rc = SNES_SAVE_NOBATTERY; st->restored_bytes = 0u;
    st->commit_rc = SNES_SAVE_NOTPENDING; st->committed_bytes = 0u;
    st->commits = 0u; st->dirty_frames = 0u; st->pending = 0u; st->quiet_frames = 0u;
    st->begin_rc = 0; st->mkdir_rc = 0; st->end_rc = 0;
    build_path(st);
    /* A restored or freshly zeroed image is the baseline: whatever the core
       flagged during load is not a player write. */
    if (s) snes_core_battery_clear_dirty(s);
    return st->ram_size ? 1 : 0;
}

int snes_save_restore(struct snes_save_state *st, Snes *s, unsigned char *scratch)
{
    FILE *f; long end; unsigned len, done;

    if (!st || !s || !scratch) return SNES_SAVE_ELOAD;
    if (!st->ram_size) { st->restore_rc = SNES_SAVE_NOBATTERY; return st->restore_rc; }

    f = fopen(st->path, "rb");
    if (!f) { st->restore_rc = SNES_SAVE_NOFILE; return st->restore_rc; }

    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); st->restore_rc = SNES_SAVE_ESIZE; return st->restore_rc; }
    end = ftell(f);
    if (fseek(f, 0, SEEK_SET) != 0 || end < 0) { fclose(f); st->restore_rc = SNES_SAVE_ESIZE; return st->restore_rc; }
    len = (unsigned)end;
    if (len != st->ram_size) { fclose(f); st->restore_rc = SNES_SAVE_ESIZE; return st->restore_rc; }

    done = 0;
    while (done < len) {
        size_t got = fread(scratch + done, 1, len - done, f);
        if (got == 0) break;
        done += (unsigned)got;
    }
    fclose(f);
    if (done != len) { st->restore_rc = SNES_SAVE_EREAD; return st->restore_rc; }

    if (!snes_core_battery_load(s, scratch, len)) { st->restore_rc = SNES_SAVE_ELOAD; return st->restore_rc; }
    snes_core_battery_clear_dirty(s);
    st->restored_bytes = len;
    st->pending = 0u; st->quiet_frames = 0u;
    st->restore_rc = SNES_SAVE_OK;
    return st->restore_rc;
}

int snes_save_observe(struct snes_save_state *st, Snes *s)
{
    if (!st || !s || !st->ram_size) return 0;
    if (snes_core_battery_dirty(s)) {
        snes_core_battery_clear_dirty(s);
        st->dirty_frames++;
        st->pending = 1u;
        st->quiet_frames = 0u;
        return 0;
    }
    if (st->pending) {
        st->quiet_frames++;
        if (st->quiet_frames == SNES_SAVE_SETTLE_FRAMES) return 1;
    }
    return 0;
}

static int write_inside(struct snes_save_state *st, const unsigned char *bytes, unsigned len)
{
    FILE *f; unsigned off = 0;

    st->mkdir_rc = plat_savedata_mkdir(SNES_SAVE_DIR);
    if (st->mkdir_rc != PLAT_SD_OK) return SNES_SAVE_EMKDIR;

    f = fopen(st->path, "wb");
    if (!f) return SNES_SAVE_EOPEN;
    while (off < len) {
        unsigned want = len - off;
        size_t put;
        if (want > 4096u) want = 4096u;
        put = fwrite(bytes + off, 1, want, f);
        if (put != want) { fclose(f); return SNES_SAVE_EWRITE; }
        off += want;
    }
    fflush(f);
    fclose(f);
    return SNES_SAVE_OK;
}

int snes_save_commit(struct snes_save_state *st, Snes *s, unsigned char *scratch)
{
    int inner, n;

    if (!st || !s || !scratch) return SNES_SAVE_ELOAD;
    if (!st->ram_size) { st->commit_rc = SNES_SAVE_NOBATTERY; return st->commit_rc; }
    if (!st->pending)  { st->commit_rc = SNES_SAVE_NOTPENDING; return st->commit_rc; }

    /* Bytes are prepared OUTSIDE the window, which stays as short as possible. */
    n = snes_core_battery_save(s, scratch);
    if (n <= 0 || (unsigned)n != st->ram_size) { st->commit_rc = SNES_SAVE_ESIZE; return st->commit_rc; }

    st->begin_rc = plat_savedata_begin_write();
    if (st->begin_rc != PLAT_SD_OK) { st->commit_rc = SNES_SAVE_EWINDOW; return st->commit_rc; }

    inner = write_inside(st, scratch, (unsigned)n);

    /* ALWAYS: the unmount inside end_write is the commit and the read-only restore. */
    st->end_rc = plat_savedata_end_write();

    if (inner != SNES_SAVE_OK) { st->commit_rc = inner; return st->commit_rc; }
    if (st->end_rc == PLAT_SD_ERESTORE) { st->commit_rc = SNES_SAVE_ERESTORE; return st->commit_rc; }
    if (st->end_rc != PLAT_SD_OK) { st->commit_rc = SNES_SAVE_EEND; return st->commit_rc; }

    st->committed_bytes = (unsigned)n;
    st->commits++;
    st->pending = 0u; st->quiet_frames = 0u;
    st->commit_rc = SNES_SAVE_OK;
    return st->commit_rc;
}

const char *snes_save_rcname(int rc)
{
    switch (rc) {
    case SNES_SAVE_OK:         return "OK";
    case SNES_SAVE_NOBATTERY:  return "NO BATTERY";
    case SNES_SAVE_NOFILE:     return "NO FILE";
    case SNES_SAVE_NOTPENDING: return "NOT PENDING";
    case SNES_SAVE_ESIZE:      return "SIZE MISMATCH";
    case SNES_SAVE_ELOAD:      return "CORE REFUSED";
    case SNES_SAVE_EOPEN:      return "OPEN FAILED";
    case SNES_SAVE_EWINDOW:    return "WINDOW REFUSED";
    case SNES_SAVE_EMKDIR:     return "MKDIR FAILED";
    case SNES_SAVE_EWRITE:     return "WRITE FAILED";
    case SNES_SAVE_ERESTORE:   return "RO MOUNT NOT BACK";
    case SNES_SAVE_EEND:       return "END WRITE FAILED";
    case SNES_SAVE_EREAD:      return "READ FAILED";
    default: break;
    }
    return "?";
}
