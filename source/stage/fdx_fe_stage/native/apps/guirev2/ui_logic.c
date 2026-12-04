/* FRONTEND_ACTIVE UI polish: pure decision logic. See ui_logic.h.
 * No syscalls, no allocation, no globals. SPDX: original work. */
#include "ui_logic.h"

/* ------------------------------------------------------------ modal ---- */
void ui_modal_open(ui_modal_t *m, int kind, uil_u32 t_ms) {
    m->open = 1; m->kind = kind; m->sel = UIM_SEL_CANCEL; m->latched = 0; m->opened_ms = t_ms;
}
void ui_modal_close(ui_modal_t *m) { m->open = 0; m->sel = UIM_SEL_CANCEL; m->latched = 0; }

int ui_modal_input(ui_modal_t *m, uil_u32 edges) {
    if (!m->open) return UIM_NONE;
    if (m->latched) return UIM_IGNORED;                 /* accepted once: nothing can fire again */
    if (edges & UI_K_CIRCLE) { ui_modal_close(m); return UIM_CANCELLED; }   /* cancel wins over anything pressed with it */
    if ((edges & UI_K_LEFT) && m->sel != UIM_SEL_CANCEL)  { m->sel = UIM_SEL_CANCEL;  return UIM_MOVED; }
    if ((edges & UI_K_RIGHT) && m->sel != UIM_SEL_CONFIRM) { m->sel = UIM_SEL_CONFIRM; return UIM_MOVED; }
    if (edges & UI_K_CROSS) {
        if (m->sel == UIM_SEL_CANCEL) { ui_modal_close(m); return UIM_CANCELLED; }
        m->latched = 1; return UIM_ACCEPTED;
    }
    return UIM_NONE;
}

/* ------------------------------------------------------------- exit ---- */
int ui_exit_begin(ui_exit_t *e, int kind, uil_u32 t_ms) {
    if (e->phase != UIX_IDLE) return 0;                  /* duplicate request: ignored */
    e->phase = UIX_RUN; e->kind = kind; e->t0 = t_ms; e->t_fade0 = 0;
    e->fav = UIX_TASK_IDLE; e->audio = UIX_TASK_IDLE; e->requested = 0; e->why = 0;
    return 1;
}
static int task_done(int s) { return s == UIX_TASK_OK || s == UIX_TASK_SKIPPED; }
int ui_exit_tick(ui_exit_t *e, uil_u32 t_ms, int fav, int audio, uil_u32 *req) {
    uil_u32 r = 0;
    e->fav = fav; e->audio = audio;
    if (e->phase == UIX_RUN || e->phase == UIX_WAIT) {
        uil_u32 dt = t_ms - e->t0;
        if (!(e->requested & UIX_REQ_FAV_FLUSH)) { e->requested |= UIX_REQ_FAV_FLUSH; r |= UIX_REQ_FAV_FLUSH; }
        else if (fav == UIX_TASK_FAILED) { e->phase = UIX_ABORT; e->why = "Favorites could not be saved"; }
        else if (audio == UIX_TASK_FAILED) { e->phase = UIX_ABORT; e->why = "Audio could not be stopped"; }
        else {
            if (task_done(fav) && dt >= UIX_AUDIO_AT_MS && !(e->requested & UIX_REQ_AUDIO_STOP)) { e->requested |= UIX_REQ_AUDIO_STOP; r |= UIX_REQ_AUDIO_STOP; }
            int all = task_done(fav) && (e->requested & UIX_REQ_AUDIO_STOP) && task_done(audio) && !(r & UIX_REQ_AUDIO_STOP);
            if (all && dt >= UIX_MIN_MS) { e->phase = UIX_FADE; e->t_fade0 = t_ms; }
            else if (dt >= UIX_TIMEOUT_MS) {
                e->phase = UIX_ABORT;
                e->why = !task_done(fav) ? "Saving favorites did not finish in time" : "Audio did not stop in time";
            } else if (dt >= UIX_MIN_MS) e->phase = UIX_WAIT;
        }
    } else if (e->phase == UIX_FADE) {
        if (t_ms - e->t_fade0 >= UIX_FADE_MS) e->phase = UIX_DONE;
    }
    if (req) *req = r;
    return e->phase;
}
int ui_exit_progress_q8(const ui_exit_t *e, uil_u32 t_ms, uil_u32 from_ms, uil_u32 len_ms) {
    if (e->phase == UIX_IDLE) return 0;
    uil_u32 dt = t_ms - e->t0;
    if (dt <= from_ms) return 0;
    if (!len_ms || dt - from_ms >= len_ms) return 256;
    return (int)(((dt - from_ms) * 256u) / len_ms);
}
int ui_exit_fade_q8(const ui_exit_t *e, uil_u32 t_ms) {
    if (e->phase == UIX_DONE) return 256;
    if (e->phase != UIX_FADE) return 0;
    uil_u32 d = t_ms - e->t_fade0;
    return d >= UIX_FADE_MS ? 256 : (int)((d * 256u) / UIX_FADE_MS);
}
const char *ui_exit_status(const ui_exit_t *e) {
    switch (e->phase) {
    case UIX_ABORT: return e->why ? e->why : "Shutdown stopped";
    case UIX_FADE: case UIX_DONE: return "Goodbye";
    case UIX_IDLE: return "";
    default: break;
    }
    if (e->fav == UIX_TASK_RUNNING || !(e->requested & UIX_REQ_FAV_FLUSH)) return "Saving favorites...";
    if (e->audio == UIX_TASK_RUNNING) return "Fading out audio...";
    if (e->phase == UIX_WAIT) return task_done(e->fav) ? "Waiting for audio to stop..." : "Waiting for favorites to save...";
    if (task_done(e->audio)) return "Audio stopped - closing";
    if (e->fav == UIX_TASK_OK) return "Favorites saved";
    return "Closing LUAp0rt";
}

/* ----------------------------------------------------------- scroll ---- */
int ui_scroll_first(int sel, int n, int visible, int cur_first) {
    if (visible <= 0 || n <= visible) return 0;
    int margin = visible >= 3 ? 1 : 0, first = cur_first;
    if (sel < 0) sel = 0;
    if (sel > n - 1) sel = n - 1;
    if (sel < first + margin) first = sel - margin;
    if (sel > first + visible - 1 - margin) first = sel - visible + 1 + margin;
    if (first < 0) first = 0;
    if (first > n - visible) first = n - visible;
    return first;
}
int ui_scroll_ease(int cur_px, int target_px) {
    int d = target_px - cur_px;
    if (d >= -1 && d <= 1) return target_px;
    int step = d / 4;
    if (step == 0) step = d > 0 ? 1 : -1;
    return cur_px + step;
}

/* ------------------------------------------------------------ alpha ---- */
static int is_alnum(unsigned char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
static unsigned char up(unsigned char c) { return (c >= 'a' && c <= 'z') ? (unsigned char)(c - 32) : c; }
static const char *norm_start(const char *s) {
    if (!s) return "";
    while (*s && !is_alnum((unsigned char)*s) && (unsigned char)*s < 0x80) s++;
    return s;
}
int ui_alpha_bucket(const char *title) {
    unsigned char c = up((unsigned char)*norm_start(title));
    if (c >= 'A' && c <= 'E') return 1;
    if (c >= 'F' && c <= 'K') return 2;
    if (c >= 'L' && c <= 'P') return 3;
    if (c >= 'Q' && c <= 'U') return 4;
    if (c >= 'V' && c <= 'Z') return 5;
    return 0;                                            /* digits, symbols, non-ASCII, empty */
}
const char *ui_alpha_label(int b) {
    static const char *L[UI_ALPHA_N] = { "0-9", "A-E", "F-K", "L-P", "Q-U", "V-Z" };
    return (b >= 0 && b < UI_ALPHA_N) ? L[b] : "";
}
void ui_alpha_index(int n, int (*bucket_of)(void *ctx, int i), void *ctx, int first[UI_ALPHA_N], int count[UI_ALPHA_N]) {
    for (int b = 0; b < UI_ALPHA_N; b++) { first[b] = -1; count[b] = 0; }
    for (int i = 0; i < n; i++) {
        int b = bucket_of(ctx, i);
        if (b < 0 || b >= UI_ALPHA_N) b = 0;
        if (first[b] < 0) first[b] = i;
        count[b]++;
    }
}
int ui_alpha_bucket_of_index(const int first[UI_ALPHA_N], const int count[UI_ALPHA_N], int idx) {
    for (int b = 0; b < UI_ALPHA_N; b++)
        if (count[b] > 0 && idx >= first[b] && idx < first[b] + count[b]) return b;
    return 0;
}
int ui_alpha_jump(const int first[UI_ALPHA_N], const int count[UI_ALPHA_N], int n, int idx, int dir) {
    if (n <= 0) return idx;
    int cur = ui_alpha_bucket_of_index(first, count, idx);
    if (dir > 0) {
        for (int b = cur + 1; b < UI_ALPHA_N; b++) if (count[b] > 0) return first[b];
        return idx;
    }
    if (dir < 0) {
        for (int b = cur - 1; b >= 0; b--) if (count[b] > 0) return first[b];
        if (count[cur] > 0 && idx != first[cur]) return first[cur];
    }
    return idx;
}
int ui_title_cmp(const char *a, const char *b) {
    int ba = ui_alpha_bucket(a), bb = ui_alpha_bucket(b);
    if (ba != bb) return ba - bb;
    const unsigned char *p = (const unsigned char *)norm_start(a), *q = (const unsigned char *)norm_start(b);
    while (*p && *q) {
        unsigned char x = up(*p), y = up(*q);
        if (x != y) return (int)x - (int)y;
        p++; q++;
    }
    return (int)up(*p) - (int)up(*q);
}
int ui_jump_gate(ui_jump_gate_t *g, uil_u32 held, uil_u32 edges, uil_u32 t_ms) {
    if (g->pending) {
        uil_u32 other = g->key == UI_K_L2 ? UI_K_R2 : UI_K_L2;
        if (held & (UI_K_L1 | UI_K_R1 | other)) { g->pending = 0; return 0; }   /* a chord is forming: never a jump */
        if (!(held & g->key) || t_ms - g->t0 >= UI_JUMP_CONFIRM_MS) {
            g->pending = 0;
            return g->key == UI_K_L2 ? -1 : 1;
        }
        return 0;
    }
    uil_u32 trig = edges & (UI_K_L2 | UI_K_R2);
    if (!trig || trig == (UI_K_L2 | UI_K_R2)) return 0;
    uil_u32 other = trig == UI_K_L2 ? UI_K_R2 : UI_K_L2;
    if (held & (UI_K_L1 | UI_K_R1 | other)) return 0;
    g->pending = 1; g->t0 = t_ms; g->key = trig;
    return 0;
}

/* ------------------------------------------------------- rom source ---- */
static int has_prefix(const char *s, const char *p) { while (*p) { if (*s++ != *p++) return 0; } return 1; }
const char *ui_rom_source(const char *dir) {
    if (!dir || !*dir) return "Unknown";
    if (has_prefix(dir, "/luaport_usb") || has_prefix(dir, "/mnt/usb")) return "USB";
    if (has_prefix(dir, "/temp0")) return "Internal / Staged";
    if (has_prefix(dir, "/mnt/nfs") || has_prefix(dir, "/mnt/smb") || has_prefix(dir, "/mnt/net") || has_prefix(dir, "smb:")) return "Network";
    if (has_prefix(dir, "/data") || has_prefix(dir, "/user") || has_prefix(dir, "/mnt/sandbox") || has_prefix(dir, "/savedata")) return "Internal";
    return "Unknown";
}

/* ------------------------------------------------------------- user ---- */
int ui_user_label(const char *raw, int raw_cap, char *out, int cap) {
    static const char FB[] = "Player";
    char t[UI_USER_MAX * 4 + 4]; int n = 0, real = 0;
    if (raw) {
        for (int i = 0; i < raw_cap && raw[i] && n < (int)sizeof(t) - 1; i++) {
            unsigned char c = (unsigned char)raw[i];
            t[n++] = (c >= 0x20 && c < 0x7F) ? (char)c : '?';
        }
    }
    t[n] = 0;
    int s = 0; while (s < n && t[s] == ' ') s++;
    int e = n; while (e > s && t[e - 1] == ' ') e--;
    for (int i = s; i < e; i++) if (t[i] != '?') { real = 1; break; }
    int k = 0;
    if (!real) { while (FB[k] && k < cap - 1) { out[k] = FB[k]; k++; } out[k] = 0; return 0; }
    int len = e - s;
    if (len > UI_USER_MAX) {
        for (int i = 0; i < UI_USER_MAX - 3 && k < cap - 1; i++) out[k++] = t[s + i];
        for (int i = 0; i < 3 && k < cap - 1; i++) out[k++] = '.';
    } else {
        for (int i = 0; i < len && k < cap - 1; i++) out[k++] = t[s + i];
    }
    out[k] = 0;
    return 1;
}

/* -------------------------------------------------------- favorites ---- */
uil_u32 ui_fnv32(const uil_u8 *p, uil_u32 n) { uil_u32 h = 0x811C9DC5u; for (uil_u32 i = 0; i < n; i++) { h ^= p[i]; h *= 0x01000193u; } return h; }
void ui_favs_clear(ui_favs_t *f) { f->n = 0; }
int ui_favs_find(const ui_favs_t *f, int sys, uil_u64 key) {
    for (int i = 0; i < f->n; i++) if (f->e[i].sys == (uil_u8)sys && f->e[i].key == key) return i;
    return -1;
}
int ui_favs_toggle(ui_favs_t *f, int sys, uil_u64 key, const char *name) {
    int i = ui_favs_find(f, sys, key);
    if (i >= 0) { for (int k = i; k < f->n - 1; k++) f->e[k] = f->e[k + 1]; f->n--; return 0; }
    if (f->n >= UI_FAV_MAX) return -1;
    for (int k = f->n; k > 0; k--) f->e[k] = f->e[k - 1];
    f->e[0].sys = (uil_u8)sys; f->e[0].key = key;
    int k = 0; if (name) for (; name[k] && k < UI_FAV_NAME_MAX - 1; k++) f->e[0].name[k] = name[k];
    for (; k < UI_FAV_NAME_MAX; k++) f->e[0].name[k] = 0;
    f->n++;
    return 1;
}
static void put32(uil_u8 *p, uil_u32 v) { p[0] = (uil_u8)v; p[1] = (uil_u8)(v >> 8); p[2] = (uil_u8)(v >> 16); p[3] = (uil_u8)(v >> 24); }
static uil_u32 get32(const uil_u8 *p) { return (uil_u32)p[0] | ((uil_u32)p[1] << 8) | ((uil_u32)p[2] << 16) | ((uil_u32)p[3] << 24); }
int ui_favs_serialize(const ui_favs_t *f, uil_u8 *buf, uil_u32 cap) {
    if (f->n < 0 || f->n > UI_FAV_MAX) return 0;
    uil_u32 need = UI_FAV_HDR_BYTES + (uil_u32)f->n * UI_FAV_REC_BYTES;
    if (need > cap) return 0;
    for (uil_u32 i = 0; i < need; i++) buf[i] = 0;
    for (int i = 0; i < f->n; i++) {
        uil_u8 *r = buf + UI_FAV_HDR_BYTES + (uil_u32)i * UI_FAV_REC_BYTES;
        r[0] = f->e[i].sys;
        put32(r + 8, (uil_u32)f->e[i].key); put32(r + 12, (uil_u32)(f->e[i].key >> 32));
        for (int k = 0; k < UI_FAV_NAME_MAX - 1 && f->e[i].name[k]; k++) r[16 + k] = (uil_u8)f->e[i].name[k];
    }
    put32(buf + 0, UI_FAV_MAGIC); put32(buf + 4, UI_FAV_VERSION); put32(buf + 8, (uil_u32)f->n);
    put32(buf + 12, ui_fnv32(buf + UI_FAV_HDR_BYTES, need - UI_FAV_HDR_BYTES));
    return (int)need;
}
int ui_favs_parse(ui_favs_t *f, const uil_u8 *buf, uil_u32 n) {
    f->n = 0;
    if (!buf || n < UI_FAV_HDR_BYTES) return 0;
    if (get32(buf) != UI_FAV_MAGIC || get32(buf + 4) != UI_FAV_VERSION) return 0;
    uil_u32 cnt = get32(buf + 8);
    if (cnt > UI_FAV_MAX || n != UI_FAV_HDR_BYTES + cnt * UI_FAV_REC_BYTES) return 0;
    if (get32(buf + 12) != ui_fnv32(buf + UI_FAV_HDR_BYTES, n - UI_FAV_HDR_BYTES)) return 0;
    for (uil_u32 i = 0; i < cnt; i++) {
        const uil_u8 *r = buf + UI_FAV_HDR_BYTES + i * UI_FAV_REC_BYTES;
        if (r[0] >= 8) { f->n = 0; return 0; }
        uil_u64 key = (uil_u64)get32(r + 8) | ((uil_u64)get32(r + 12) << 32);
        if (ui_favs_find(f, r[0], key) >= 0) continue;   /* duplicate record: keep the first */
        ui_fav_t *e = &f->e[f->n++];
        e->sys = r[0]; e->key = key;
        for (int k = 0; k < UI_FAV_NAME_MAX; k++) e->name[k] = (char)r[16 + k];
        e->name[UI_FAV_NAME_MAX - 1] = 0;
    }
    return 1;
}

/* ------------------------------------------------------------ hints ---- */
static int H(ui_hint_t *out, int n, int max, int b, int b2, const char *l) {
    if (n < max) { out[n].btn = b; out[n].btn2 = b2; out[n].label = l; return n + 1; }
    return n;
}
int ui_footer_hints(int ctx, uil_u32 fl, ui_hint_t *o, int max) {
    int n = 0;
    switch (ctx) {
    case UIC_DASH_PICKER:
        n = H(o, n, max, UIB_DPAD, -1, "Navigate");
        n = H(o, n, max, UIB_CROSS, -1, (fl & UIC_F_PICKER_SYS) ? "Open" : "Settings");
        n = H(o, n, max, UIB_R1, -1, "Menu");
        break;
    case UIC_DASH_ROW:
        n = H(o, n, max, UIB_DPAD, -1, "Navigate");
        if (fl & UIC_F_ROW_CARDS) n = H(o, n, max, UIB_CROSS, -1, "Open game");
        n = H(o, n, max, UIB_CIRCLE, -1, "Back");
        break;
    case UIC_DASH_MENU: case UIC_PAGE_MENU:
        n = H(o, n, max, UIB_DPAD_V, -1, "Choose");
        n = H(o, n, max, UIB_CROSS, -1, "Select");
        n = H(o, n, max, UIB_CIRCLE, -1, "Close");
        break;
    case UIC_DASH_MENU_AUDIO: case UIC_PAGE_MENU_AUDIO:
        n = H(o, n, max, UIB_DPAD_H, -1, "Music");
        n = H(o, n, max, UIB_L2, UIB_R2, "Effects");
        n = H(o, n, max, UIB_CROSS, -1, "Mute music");
        n = H(o, n, max, UIB_SQUARE, -1, "Mute effects");
        n = H(o, n, max, UIB_CIRCLE, -1, "Close");
        break;
    case UIC_PAGE_FLOW:
        if (fl & UIC_F_HAS_GAMES) n = H(o, n, max, UIB_DPAD_H, -1, "Browse");
        if ((fl & UIC_F_HAS_GAMES) && (fl & UIC_F_ALPHA)) n = H(o, n, max, UIB_L2, UIB_R2, "Jump A-Z");
        if (fl & UIC_F_HAS_GAMES) n = H(o, n, max, UIB_CROSS, -1, "Details");
        n = H(o, n, max, UIB_R1, -1, "Menu");
        n = H(o, n, max, UIB_CIRCLE, -1, "Dashboard");
        break;
    case UIC_PAGE_ACTIONS:
        n = H(o, n, max, UIB_DPAD_V, -1, "Choose");
        n = H(o, n, max, UIB_CROSS, -1, "Select");
        n = H(o, n, max, UIB_CIRCLE, -1, "Back");
        break;
    case UIC_MODAL:
        n = H(o, n, max, UIB_DPAD_H, -1, "Choose");
        n = H(o, n, max, UIB_CROSS, -1, "Select");
        n = H(o, n, max, UIB_CIRCLE, -1, "Cancel");
        break;
    case UIC_NOTICE:
        n = H(o, n, max, UIB_CROSS, -1, "OK");
        break;
    default: break;                                      /* UIC_EXITING: no controls */
    }
    return n;
}
uil_u32 ui_hints_sig(const ui_hint_t *h, int n) {
    uil_u32 s = 0x811C9DC5u;
    for (int i = 0; i < n; i++) {
        s = (s ^ (uil_u32)(h[i].btn + 1)) * 0x01000193u;
        s = (s ^ (uil_u32)(h[i].btn2 + 1)) * 0x01000193u;
        for (const char *p = h[i].label; p && *p; p++) s = (s ^ (unsigned char)*p) * 0x01000193u;
    }
    return s ^ (uil_u32)n;
}
/* UX1 RESUME BEGIN */
#if GUIREV2_RESUME_ANY
/* ----------------------------------------------------------- resume ---- */
int ui_resume_system(int ctx_valid, uil_u32 ctx_sys, int n_systems) {
    if (!ctx_valid || n_systems <= 0 || ctx_sys >= (uil_u32)n_systems) return -1;
    return (int)ctx_sys;
}
int ui_resume_index(const char *path, int path_cap, uil_u32 hint, int n,
                    const char *(*name_of)(void *ctx, int i, int *len), void *ctx, int *how) {
    const int fb = (n > 0 && hint < (uil_u32)n) ? (int)hint : 0;      /* the pre-UX1 rule */
    int fs = 0, end = -1, nl = 0;
    *how = UIR_FALLBACK;
    if (!path) return fb;
    for (int k = 0; k < path_cap; k++) {                             /* the launched file's name: the last path component */
        if (!path[k]) { end = k; break; }
        if (path[k] == '/') fs = k + 1;
    }
    if (end <= fs) return fb;                                        /* unterminated (-1), or no file name */
    for (int k = 0; k < n; k++) {                                    /* from the recorded game onward, wrapping: k = 0 is the hint itself */
        const int i = fb + k < n ? fb + k : fb + k - n;
        const char *nm = name_of(ctx, i, &nl);
        if (nm && nl == end - fs && !__builtin_memcmp(nm, path + fs, (unsigned long)nl)) {
            *how = (k == 0 && (uil_u32)fb == hint) ? UIR_HINT : UIR_NAME; return i;
        }
    }
    return fb;
}
#endif
/* UX1 RESUME END */
/* UX2 LOADING IDENTITY BEGIN */
#if GUIREV2_UX2_LOADING_IDENTITY
/* ------------------------------------------------- loading-splash title ---- */
int ui_load_title_fit(const char *title, const char *fallback, int max_w, int (*tw)(int kind, const char *s),
                      const int *kinds, int nk, char *out, int cap) {
    int n = 0, k = 0;
    for (const unsigned char *p = (const unsigned char *)title; p && *p && n < cap - 1; p++)
        if (*p > 0x20 ? *p < 0x7F : (*p == 0x20 && n)) out[n++] = (char)*p;        /* printable ASCII; no leading space */
    while (n && out[n - 1] == ' ') n--;
    if (!n) while (fallback[n] && n < cap - 1) { out[n] = fallback[n]; n++; }      /* nothing usable: the fallback text */
    out[n] = 0;
    while (k < nk - 1 && tw(kinds[k], out) > max_w) k++;                           /* the largest kind it fits at */
    if (tw(kinds[k], out) > max_w) {                                               /* fits at none: cut, end in "..." */
        if (n > cap - 4) n = cap - 4;
        do {
            while (n > 0 && out[n - 1] == ' ') n--;
            out[n] = '.'; out[n + 1] = '.'; out[n + 2] = '.'; out[n + 3] = 0;
        } while (tw(kinds[k], out) > max_w && n-- > 0);
    }
    return k;
}
#endif
/* UX2 LOADING IDENTITY END */
