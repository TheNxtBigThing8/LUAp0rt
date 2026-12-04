/* LUAp0rt SNES -- adapters/snes/snes_store.c  (see snes_store.h) */
#include "snes_store.h"

int snes_store_init(struct snes_store *st, void *G, void *dlsym_fn)
{
    if (!st) return 0;
    st->G = G; st->open = 0; st->close = 0; st->lseek = 0; st->getdents = 0;
    st->getdents_name = "(unresolved)"; st->ready = 0u;
    if (!G || !dlsym_fn) return 0;

    st->open  = SYM(G, dlsym_fn, LIBKERNEL_HANDLE, "sceKernelOpen");
    st->close = SYM(G, dlsym_fn, LIBKERNEL_HANDLE, "sceKernelClose");
    st->lseek = SYM(G, dlsym_fn, LIBKERNEL_HANDLE, "sceKernelLseek");
    st->getdents = SYM(G, dlsym_fn, LIBKERNEL_HANDLE, "sceKernelGetdents");
    if (st->getdents) st->getdents_name = "sceKernelGetdents";
    else {
        st->getdents = SYM(G, dlsym_fn, LIBKERNEL_HANDLE, "getdents");
        if (st->getdents) st->getdents_name = "getdents";
    }
    st->ready = (st->open && st->close && st->getdents) ? 1u : 0u;
    return (int)st->ready;
}

static unsigned s_len(const char *s) { unsigned n = 0; if (s) while (s[n]) n++; return n; }

static int ends_with_ci(const char *name, unsigned len, const char *ext /* "sfc" */)
{
    unsigned i, elen = 3;
    if (len < elen + 1u) return 0;
    if (name[len - elen - 1u] != '.') return 0;
    for (i = 0; i < elen; i++) {
        char c = name[len - elen + i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != ext[i]) return 0;
    }
    return 1;
}

/* dir + '/' + name(namlen) + NUL into out[cap]; REJECTS rather than truncates. */
static int join(char *out, unsigned cap, const char *dir, const char *name, unsigned namlen)
{
    unsigned dl = s_len(dir), need, i, p = 0;
    while (dl > 0u && dir[dl - 1u] == '/') dl--;
    if (dl >= cap || namlen >= cap) return 0;
    need = dl + 1u + namlen + 1u;
    if (need > cap) return 0;
    for (i = 0; i < dl; i++) out[p++] = dir[i];
    out[p++] = '/';
    for (i = 0; i < namlen; i++) out[p++] = name[i];
    out[p] = '\0';
    return 1;
}

static unsigned file_size(struct snes_store *st, const char *path)
{
    s32 fd; s64 end;
    if (!st->open || !st->lseek || !st->close) return 0u;
    fd = (s32)NC(st->G, st->open, (u64)path, (u64)SNES_STORE_O_RDONLY, 0, 0, 0, 0);
    if (fd < 0) return 0u;
    end = (s64)NC(st->G, st->lseek, (u64)fd, 0, 2 /* SEEK_END */, 0, 0, 0);
    NC(st->G, st->close, (u64)fd, 0, 0, 0, 0, 0);
    if (end < 0) return 0u;
    if (end > 0x7FFFFFFF) return 0x7FFFFFFFu;
    return (unsigned)end;
}

static void sort_entries(struct snes_lib *lib)
{
    /* Insertion sort on the display name; 64 entries at most. */
    unsigned i, j;
    for (i = 1; i < lib->count; i++) {
        struct snes_lib_entry tmp = lib->e[i];
        j = i;
        while (j > 0) {
            const char *a = lib->e[j - 1].name, *b = tmp.name;
            unsigned k = 0; int cmp = 0;
            for (;;) {
                char ca = a[k], cb = b[k];
                if (ca >= 'a' && ca <= 'z') ca = (char)(ca - 32);
                if (cb >= 'a' && cb <= 'z') cb = (char)(cb - 32);
                if (ca != cb) { cmp = (ca < cb) ? -1 : 1; break; }
                if (!ca) break;
                k++;
            }
            if (cmp <= 0) break;
            lib->e[j] = lib->e[j - 1];
            j--;
        }
        lib->e[j] = tmp;
    }
}

int snes_store_scan(struct snes_store *st, const char *dir,
                    struct snes_lib *lib, u8 *dirbuf, unsigned cap)
{
    s32 fd; unsigned calls = 0;
    unsigned i;

    if (!st || !st->ready || !dir || !lib || !dirbuf || cap < 64u) return -22;

    lib->count = 0; lib->seen = 0; lib->rej_ext = 0; lib->rej_dir = 0;
    lib->rej_hidden = 0; lib->rej_toolong = 0; lib->rej_size = 0;
    lib->overflow = 0; lib->calls = 0; lib->last_rc = 0; lib->capped = 0;

    fd = (s32)NC(st->G, st->open, (u64)dir,
                 (u64)(SNES_STORE_O_RDONLY | SNES_STORE_O_DIRECTORY), 0, 0, 0, 0);
    if (fd < 0) { lib->last_rc = fd; return fd; }

    for (;;) {
        s32 nread; unsigned off = 0;
        if (calls >= SNES_STORE_MAX_CALLS) { lib->capped = 1u; break; }
        nread = (s32)NC(st->G, st->getdents, (u64)fd, (u64)dirbuf, (u64)cap, 0, 0, 0);
        calls++;
        lib->last_rc = nread;
        if (nread <= 0) break;

        while (off < (unsigned)nread) {
            unsigned reclen, namlen, type; const char *name;
            /* FreeBSD dirent: +0 u32 fileno, +4 u16 reclen, +6 u8 type, +7 u8 namlen, +8 name */
            if ((unsigned)nread - off < 8u) break;
            reclen = (unsigned)dirbuf[off + 4] | ((unsigned)dirbuf[off + 5] << 8);
            if (reclen == 0u || reclen < 8u || reclen > (unsigned)nread - off) break;
            type   = dirbuf[off + 6];
            namlen = dirbuf[off + 7];
            name   = (const char *)(dirbuf + off + 8);
            if (namlen > reclen - 8u) break;
            off += reclen;

            lib->seen++;
            if (namlen == 0u || name[0] == '.') { lib->rej_hidden++; continue; }
            if (type == 4u /* DT_DIR */)        { lib->rej_dir++;    continue; }
            if (!ends_with_ci(name, namlen, "sfc") && !ends_with_ci(name, namlen, "smc")) {
                lib->rej_ext++; continue;
            }
            if (lib->count >= SNES_LIB_MAX_ENTRIES) { lib->overflow++; continue; }
            {
                struct snes_lib_entry *e = &lib->e[lib->count];
                unsigned k, nl = namlen - 4u;   /* strip ".ext" */
                if (!join(e->path, SNES_LIB_PATH_MAX, dir, name, namlen)) {
                    lib->rej_toolong++; continue;
                }
                if (nl > SNES_LIB_NAME_MAX - 1u) nl = SNES_LIB_NAME_MAX - 1u;
                for (k = 0; k < nl; k++) e->name[k] = name[k];
                e->name[nl] = '\0';
                e->size = file_size(st, e->path);
                if (e->size < 0x8000u || e->size > 8u * 1024u * 1024u + 0x200u) {
                    lib->rej_size++; continue;      /* refuse before the picker */
                }
                lib->count++;
            }
        }
    }
    NC(st->G, st->close, (u64)fd, 0, 0, 0, 0, 0);
    lib->calls = calls;
    for (i = 0; i < lib->count; i++) (void)i;
    sort_entries(lib);
    return (int)lib->count;
}

const char *snes_store_errname(s32 rc)
{
    s32 e;
    if (rc >= 0) return "OK";
    e = -rc;
    switch (e) {
    case 1:  return "EPERM";
    case 2:  return "ENOENT";
    case 5:  return "EIO";
    case 9:  return "EBADF";
    case 13: return "EACCES";
    case 20: return "ENOTDIR";
    case 22: return "EINVAL";
    case 24: return "EMFILE";
    default: break;
    }
    return "negative return";
}
