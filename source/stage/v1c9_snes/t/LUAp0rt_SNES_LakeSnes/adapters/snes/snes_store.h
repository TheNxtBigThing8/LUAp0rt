/* LUAp0rt SNES -- adapters/snes/snes_store.h
 *
 * SNES-owned readable-storage primitives: directory enumeration through the
 * kernel's getdents, and the .sfc/.smc library scan built on it. Modelled on the
 * GBA consumer's proven enumeration (FreeBSD dirent layout as read on PS5
 * hardware) but owned here: no GBA file is included or copied, and the runtime
 * is not widened (S0 decision Q10: DEFER generic promotion).
 *
 * Every kernel call goes through NC()/SYM() from runtime/core.h. */
#ifndef LUAPORT_SNES_STORE_H
#define LUAPORT_SNES_STORE_H

#include "core.h"

#define SNES_STORE_O_RDONLY    0x0000u
#define SNES_STORE_O_DIRECTORY 0x20000u
#define SNES_STORE_DIRBUF      0x2000u     /* one getdents call            */
#define SNES_STORE_MAX_CALLS   4096u       /* hang guard: ~32 MB of dirents */

#define SNES_LIB_MAX_ENTRIES   64u
#define SNES_LIB_PATH_MAX      128u
#define SNES_LIB_NAME_MAX      48u

struct snes_store {
    void       *G;
    void       *open, *close, *lseek, *getdents;
    const char *getdents_name;
    unsigned    ready;
};

struct snes_lib_entry {
    char     path[SNES_LIB_PATH_MAX];
    char     name[SNES_LIB_NAME_MAX];   /* file name without extension, display */
    unsigned size;                      /* bytes, from lseek(END); 0 if unknown */
};

struct snes_lib {
    struct snes_lib_entry e[SNES_LIB_MAX_ENTRIES];
    unsigned count;        /* accepted                                     */
    unsigned seen;         /* directory entries walked                     */
    unsigned rej_ext;      /* not .sfc / .smc                              */
    unsigned rej_dir;      /* directories                                  */
    unsigned rej_hidden;   /* leading '.'                                  */
    unsigned rej_toolong;  /* path would not fit                           */
    unsigned rej_size;     /* below 32 KB or above 8 MB                    */
    unsigned overflow;     /* accepted beyond the table                    */
    unsigned calls;        /* getdents calls                               */
    s32      last_rc;
    unsigned capped;       /* the call cap was hit                         */
};

int  snes_store_init(struct snes_store *st, void *G, void *dlsym_fn);

/* Scans `dir` (e.g. "/temp0") into `lib`. dirbuf must hold SNES_STORE_DIRBUF
 * bytes. Returns the accepted count, or a negative kernel code if the directory
 * could not be opened. Deterministic order: entries are sorted by name after
 * the walk so the picker is stable across launches. */
int  snes_store_scan(struct snes_store *st, const char *dir,
                     struct snes_lib *lib, u8 *dirbuf, unsigned cap);

const char *snes_store_errname(s32 rc);

#endif
