#ifndef GUIREV2_UI_LOGIC_H
#define GUIREV2_UI_LOGIC_H
/* FRONTEND_ACTIVE UI polish (UI-01..UI-10): pure decision logic.
 *
 * Everything in this module is freestanding C with no syscalls, no drawing
 * and no globals, so the SAME object code paths the frontend runs are
 * exercised by the hosted regression harness (tools/ui_harness.c). main.c
 * maps pad edges/levels into UI_K_* bits, calls these functions, and draws
 * whatever state they return.
 * SPDX: original work. */

typedef unsigned char      uil_u8;
typedef unsigned int       uil_u32;
typedef unsigned long long uil_u64;

/* ---- abstract keys (main.c maps PAD_* onto these) --------------------- */
#define UI_K_LEFT    0x001u
#define UI_K_RIGHT   0x002u
#define UI_K_UP      0x004u
#define UI_K_DOWN    0x008u
#define UI_K_CROSS   0x010u
#define UI_K_CIRCLE  0x020u
#define UI_K_L1      0x040u
#define UI_K_R1      0x080u
#define UI_K_L2      0x100u
#define UI_K_R2      0x200u
#define UI_K_SQUARE  0x400u
#define UI_K_ANY_FACE (UI_K_CROSS | UI_K_CIRCLE | UI_K_SQUARE)

/* ---- UI-01/UI-02: confirmation modal ------------------------------------
 * One instance per modal. ui_modal_open() ALWAYS resets the selection to
 * Cancel, so no focus state survives between openings. The modal ignores
 * the press that opened it because it acts on EDGES only and the opener
 * consumed that edge in the same frame. Once accepted it is latched: no
 * further input can produce a second accept (single-press activation). */
enum { UIM_SEL_CANCEL = 0, UIM_SEL_CONFIRM = 1 };
enum { UIM_NONE = 0, UIM_MOVED, UIM_CANCELLED, UIM_ACCEPTED, UIM_IGNORED };
typedef struct {
    int open;        /* 1 while shown */
    int kind;        /* caller-defined (exit destination) */
    int sel;         /* UIM_SEL_* */
    int latched;     /* 1 after an accept: everything is ignored until reopened */
    uil_u32 opened_ms;
} ui_modal_t;
void ui_modal_open(ui_modal_t *m, int kind, uil_u32 t_ms);
void ui_modal_close(ui_modal_t *m);
/* edges: UI_K_* bits that went down THIS frame (nav repeat already applied
 * by the caller for LEFT/RIGHT). Returns UIM_*. */
int  ui_modal_input(ui_modal_t *m, uil_u32 edges);

/* ---- UI-03: exit sequencer ---------------------------------------------
 * Drives the animated shutdown. The sequencer never terminates anything
 * itself: it asks the caller to start real cleanup tasks and only reports
 * DONE once every task reported success AND the animation reached its end.
 * A task failure or a timeout ends in ABORT (the caller shows the reason
 * and returns to the dashboard) -- a timer is never taken as proof. */
enum { UIX_IDLE = 0, UIX_RUN, UIX_WAIT, UIX_FADE, UIX_DONE, UIX_ABORT };
enum { UIX_TASK_IDLE = 0, UIX_TASK_RUNNING, UIX_TASK_OK, UIX_TASK_FAILED, UIX_TASK_SKIPPED };
#define UIX_REQ_FAV_FLUSH  0x1u
#define UIX_REQ_AUDIO_STOP 0x2u
#define UIX_MIN_MS        5200u   /* the final fade never starts before this */
#define UIX_FADE_MS        800u   /* final fade to black: ~6.0 s total */
#define UIX_AUDIO_AT_MS   2400u   /* music fades while the logo settles */
#define UIX_TIMEOUT_MS   12000u   /* cleanup not finished by then -> ABORT, never a blind exit */
typedef struct {
    int phase;
    int kind;            /* exit destination (caller-defined) */
    uil_u32 t0, t_fade0;
    int fav, audio;      /* UIX_TASK_* as last reported */
    uil_u32 requested;   /* UIX_REQ_* already handed to the caller */
    const char *why;     /* ABORT reason (static string) */
} ui_exit_t;
/* 1 = accepted (only from IDLE); 0 = a sequence is already running (duplicate request) */
int  ui_exit_begin(ui_exit_t *e, int kind, uil_u32 t_ms);
/* fav/audio: current task states. *req receives UIX_REQ_* bits the caller
 * must start NOW (each bit is returned exactly once). Returns the phase. */
int  ui_exit_tick(ui_exit_t *e, uil_u32 t_ms, int fav, int audio, uil_u32 *req);
/* 0..256 animation progress helpers for the renderer */
int  ui_exit_progress_q8(const ui_exit_t *e, uil_u32 t_ms, uil_u32 from_ms, uil_u32 len_ms);
int  ui_exit_fade_q8(const ui_exit_t *e, uil_u32 t_ms);   /* 0 = clear, 256 = black */
const char *ui_exit_status(const ui_exit_t *e);           /* truthful one-liner for the screen */

/* ---- UI-04: bounded scroll list ---------------------------------------- */
/* first visible row so that `sel` is visible with a one-row margin where
 * possible; clamped to [0, n - visible]. */
int ui_scroll_first(int sel, int n, int visible, int cur_first);
/* eased pixel offset step toward target (never overshoots, settles exactly) */
int ui_scroll_ease(int cur_px, int target_px);

/* ---- UI-05: alphabetical sections -------------------------------------- */
#define UI_ALPHA_N 6
int         ui_alpha_bucket(const char *title);          /* 0..5 */
const char *ui_alpha_label(int b);                       /* "0-9","A-E",... */
/* first[b] = first sorted index of bucket b (-1 when empty), count[b]. */
void ui_alpha_index(int n, int (*bucket_of)(void *ctx, int i), void *ctx, int first[UI_ALPHA_N], int count[UI_ALPHA_N]);
int  ui_alpha_bucket_of_index(const int first[UI_ALPHA_N], const int count[UI_ALPHA_N], int idx);
/* dir +1 (R2): first index of the next populated section after the current
 * one; dir -1 (L2): first index of the previous populated section (or the
 * start of the current section when the cursor is inside it and no earlier
 * section exists). Returns idx unchanged when there is nowhere to go. */
int  ui_alpha_jump(const int first[UI_ALPHA_N], const int count[UI_ALPHA_N], int n, int idx, int dir);
/* normalized, deterministic title order: bucket first, then case-folded
 * alphanumerics-led text (leading punctuation skipped). 0 only for equal
 * normalized strings -- callers add their own tie-breakers. */
int  ui_title_cmp(const char *a, const char *b);

/* L2/R2 vs the L1+R1+L2+R2 chord: a trigger press only becomes a jump when
 * no chord partner is held at the press AND none joins within
 * UI_JUMP_CONFIRM_MS (or the trigger is released first). */
#define UI_JUMP_CONFIRM_MS 60u
typedef struct { int pending; uil_u32 t0; uil_u32 key; } ui_jump_gate_t;
int ui_jump_gate(ui_jump_gate_t *g, uil_u32 held, uil_u32 edges, uil_u32 t_ms);   /* -1, +1 or 0 */

/* ---- UI-07: ROM source label ------------------------------------------- */
const char *ui_rom_source(const char *dir);

/* ---- UI-09: user label ------------------------------------------------- */
#define UI_USER_MAX 20
/* raw may be 0/empty/garbage. Printable ASCII kept, others become '?',
 * trimmed, truncated to UI_USER_MAX chars with "...". Empty -> "Player".
 * Returns 1 when a real name was used, 0 for the fallback. */
int ui_user_label(const char *raw, int raw_cap, char *out, int cap);

/* ---- UI-08: persistent favorites (frontend metadata, never .sav/.hdr) --- */
#define UI_FAV_MAX       256
#define UI_FAV_NAME_MAX   48
#define UI_FAV_MAGIC      0x5646504Cu     /* "LPFV" */
#define UI_FAV_VERSION    1u
#define UI_FAV_REC_BYTES  64u
#define UI_FAV_HDR_BYTES  16u
#define UI_FAV_FILE_MAX  (UI_FAV_HDR_BYTES + UI_FAV_MAX * UI_FAV_REC_BYTES)
typedef struct { uil_u8 sys; uil_u64 key; char name[UI_FAV_NAME_MAX]; } ui_fav_t;
typedef struct { int n; ui_fav_t e[UI_FAV_MAX]; } ui_favs_t;
void ui_favs_clear(ui_favs_t *f);
int  ui_favs_find(const ui_favs_t *f, int sys, uil_u64 key);          /* index or -1 */
/* 1 = now a favorite (inserted at the front), 0 = removed, -1 = list full */
int  ui_favs_toggle(ui_favs_t *f, int sys, uil_u64 key, const char *name);
int  ui_favs_serialize(const ui_favs_t *f, uil_u8 *buf, uil_u32 cap);   /* bytes, 0 on overflow */
/* 1 = valid file loaded; 0 = invalid (f is left EMPTY: fail closed) */
int  ui_favs_parse(ui_favs_t *f, const uil_u8 *buf, uil_u32 n);
uil_u32 ui_fnv32(const uil_u8 *p, uil_u32 n);

/* ---- UI-10: context-aware controller hints ----------------------------- */
enum { UIB_CROSS = 0, UIB_CIRCLE, UIB_SQUARE, UIB_TRIANGLE, UIB_L1, UIB_R1, UIB_L2, UIB_R2, UIB_DPAD_H, UIB_DPAD_V, UIB_DPAD };
typedef struct { int btn; int btn2; const char *label; } ui_hint_t;     /* btn2 = -1 unless a pair (L2/R2) */
enum { UIC_DASH_PICKER = 0, UIC_DASH_ROW, UIC_DASH_MENU, UIC_DASH_MENU_AUDIO, UIC_PAGE_FLOW, UIC_PAGE_ACTIONS,
       UIC_PAGE_MENU, UIC_PAGE_MENU_AUDIO, UIC_MODAL, UIC_NOTICE, UIC_EXITING };
#define UIC_F_HAS_GAMES   0x1u
#define UIC_F_ALPHA       0x2u   /* more than one populated alphabetical section */
#define UIC_F_ROW_CARDS   0x4u   /* the focused dashboard row has a card under the cursor */
#define UIC_F_PICKER_SYS  0x8u   /* the picker focus is a system (not the Settings tile) */
int ui_footer_hints(int ctx, uil_u32 flags, ui_hint_t *out, int max);
uil_u32 ui_hints_sig(const ui_hint_t *h, int n);     /* changes whenever the visible set changes */
/* UX1 RESUME BEGIN */
#if GUIREV2_RESUME_ANY
/* ---- UX1: where the frontend lands after a game --------------------------
 * The launch context recorded at Play (system, sorted index) and the launched
 * path decide which library page reopens and which game is focused -- for
 * EVERY system, including adapters added later; nothing here names a system. */
enum { UIR_HINT = 0, UIR_NAME, UIR_FALLBACK };
/* The system whose page reopens, or -1 for the dashboard: the context must be
 * valid and name one of the n_systems library systems (never the Settings tile). */
int ui_resume_system(int ctx_valid, uil_u32 ctx_sys, int n_systems);
/* The game to focus among n sorted games. The recorded index is only a hint:
 *   UIR_HINT      the game at `hint` still carries the launched file's name
 *   UIR_NAME      another game carries it (the library changed): the first
 *                 one from the recorded position onward, wrapping
 *   UIR_FALLBACK  nobody does: `hint` when in range, else 0 (the old rule)
 * path: the launched path, read for at most path_cap bytes (no NUL inside
 * path_cap = FALLBACK). name_of(ctx, i, &len) gives game i's file name and
 * its length (it need not be NUL-terminated; 0 = no name). *how gets UIR_*.
 * name_of and how are required. */
int ui_resume_index(const char *path, int path_cap, uil_u32 hint, int n,
                    const char *(*name_of)(void *ctx, int i, int *len), void *ctx, int *how);
#endif
/* UX1 RESUME END */
/* UX2 LOADING IDENTITY BEGIN */
#if GUIREV2_UX2_LOADING_IDENTITY
/* ---- UX2: the game's title line on the loading splash ---------------------
 * Takes the launch title as it is (any system's; it may be 0, empty or
 * malformed) and gives the text to draw, fitted to max_w:
 *   - bytes outside 0x20..0x7E are dropped (the fonts are ASCII); leading and
 *     trailing spaces go; if nothing is left, `fallback` is used instead;
 *   - kinds[0..nk-1] are text kinds, largest first: the first one at which the
 *     whole text fits is chosen; if it fits at none, it is cut at the last
 *     kind and ends in "..." (never after a space).
 * tw(kind, s) is the width of s at a kind (the frontend's ui_text_w).
 * out receives the text (cap >= 8, always NUL-terminated). Returns the index
 * into kinds[] to draw with. Pure: no globals, no I/O, no allocation. */
int ui_load_title_fit(const char *title, const char *fallback, int max_w, int (*tw)(int kind, const char *s),
                      const int *kinds, int nk, char *out, int cap);
#endif
/* UX2 LOADING IDENTITY END */

#endif
