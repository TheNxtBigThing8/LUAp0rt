#ifndef LUAPORT_LAUNCH_H
#define LUAPORT_LAUNCH_H

/* LUAp0rt launch block (G1): the one piece of state shared by the frontend, the
 * launcher shell and a consumer (GBA first, SNES later).
 *
 * The SHELL owns the memory (one 0x400-byte block for the whole session) and
 * passes its address to every native entry in ext->dbg[0]. Natives read
 * ext->dbg[0] before anything else: both the frontend and the consumers reuse
 * the dbg[] registers for output later.
 *
 *   frontend -> shell -> consumer : action, system, path, title, req_check
 *   frontend -> shell -> frontend : ctx[] (opaque to everyone else)
 *   consumer -> shell -> frontend : res_session, res_frames, res_flags
 *   shell    -> frontend          : shell_flags, res_ext_status, launches
 *
 * All fields are little-endian at fixed offsets; the shell (Lua) reads and
 * writes them by offset, so the LPL_OFF_* values below are the contract and the
 * struct must match them (checked at compile time). */

#define LPL_MAGIC     0x314C504Cu      /* "LPL1" */
#define LPL_TAIL      0x5A4C504Cu      /* "LPLZ" */
#define LPL_VERSION   1u
#define LPL_SIZE      0x400u

#define LPL_ACT_NONE    0u
#define LPL_ACT_LAUNCH  1u

#define LPL_SYS_GBA     0u             /* == the frontend's consumer index */
#define LPL_SYS_SNES    1u

#define LPL_PATH_MAX    512u
#define LPL_TITLE_MAX   128u

/* shell_flags (written by the shell before every frontend entry) */
#define LPL_SF_RETURNED 0x1u           /* the previous native was a consumer */
#define LPL_SF_BLOCKED  0x2u           /* no further launches this session   */

/* res_flags (written by the consumer) */
#define LPL_RF_WROTE    0x1u           /* the consumer reported a result     */
#define LPL_RF_PLAYED   0x2u           /* at least one game frame was shown  */
#define LPL_RF_SILENT   0x4u           /* G4: the game ran WITHOUT an audio port (open failed; contained, not fatal) */

/* ---- G4: THE SESSION AUDIO PORT RECORD (reserved area, 0x2D0..0x2EF) --------
 * One sceAudioOut MAIN port is opened ONCE per process by whichever native entry
 * first needs it and is then handed from image to image through this record,
 * exactly as the display service is handed through ext. It is closed only by the
 * frontend's final (operator-exit) generation. The shell zeroes the block once
 * at session start and never writes this area, so the record survives every
 * entry. aud_magic == LPL_AUD_MAGIC with aud_handle >= 0 means "a port is open
 * and nobody is submitting to it". Counters are the ownership ledger the UDP
 * log prints; they are never cleared within a session. */
#define LPL_AUD_MAGIC      0x31445541u  /* "AUD1" */
#define LPL_AUD_OWNER_FE   1u
#define LPL_AUD_OWNER_CONS 2u
#define LPL_OFF_AUD        0x2D0
#define LPL_OFF_AUTO       0x2F0        /* G5 auto-cycle harness record (see the struct) */
#define LPL_OFF_TRACER     0x310        /* G3b universal neon-tracer record (see the struct) */
#define LPL_OFF_FIRMWARE   0x350        /* GBA_USB_BIOS universal firmware record (see struct) */
#define LPL_OFF_FS_CAPS    0x3F4        /* USB_STAGE3_WRITEPROBE filesystem capability flags */

/* req_flags (written by the frontend with the request) */
#define LPL_RQ_SPLASH_HELD 0x1u         /* the display is showing the launch splash: the consumer must not
                                          draw or blank until it presents its first game frame (G3a)      */

/* frontend status codes returned through ext->status */
#define LPL_FE_EXIT     0              /* operator exit (unchanged)          */
#define LPL_FE_LAUNCH   -840           /* a launch request is in the block   */
#define LPL_FE_STUCK    -841           /* a launch was requested but a worker thread did not stop: the shell must
                                          NOT reclaim this image's memory and must end the session              */

/* consumer-side refusals in direct mode (GBA uses its own -6xx table too) */
#define LPL_ST_NO_REQUEST   -640       /* no valid launch block: nothing is shown, nothing starts */
#define LPL_ST_NO_RELEASE   -641       /* the pad never went quiet before the game could start    */

#define LPL_OFF_MAGIC       0x000
#define LPL_OFF_VERSION     0x004
#define LPL_OFF_SIZE        0x008
#define LPL_OFF_ACTION      0x00C
#define LPL_OFF_SYSTEM      0x010
#define LPL_OFF_REQ_CHECK   0x014
#define LPL_OFF_CTX         0x018
#define LPL_OFF_SHELL_FLAGS 0x028
#define LPL_OFF_RES_EXT     0x02C
#define LPL_OFF_RES_SESSION 0x030
#define LPL_OFF_RES_FRAMES  0x034
#define LPL_OFF_RES_FLAGS   0x038
#define LPL_OFF_LAUNCHES    0x03C
#define LPL_OFF_PATH        0x040
#define LPL_OFF_TITLE       0x240
#define LPL_OFF_REQ_FLAGS   0x2C0
#define LPL_OFF_TAIL        0x3FC

struct lpl_block {
    unsigned int magic;
    unsigned int version;
    unsigned int size;
    unsigned int action;
    unsigned int system;
    unsigned int req_check;            /* FNV-1a 32 over path[] up to and including its NUL */
    unsigned int ctx[4];               /* frontend return context: [0] page consumer, [1] selected game, [2] valid, [3] reserved */
    unsigned int shell_flags;
    int          res_ext_status;       /* the consumer's ext->status as the shell read it */
    int          res_session;          /* the consumer's session result: 0 = played and ended cleanly */
    unsigned int res_frames;
    unsigned int res_flags;
    unsigned int launches;
    char         path[LPL_PATH_MAX];
    char         title[LPL_TITLE_MAX];
    unsigned int req_flags;
    unsigned char reserved0[LPL_OFF_AUD - LPL_OFF_REQ_FLAGS - 4];
    /* G4 audio port record, 0x2D0..0x2EF */
    unsigned int aud_magic;            /* LPL_AUD_MAGIC when aud_handle is an open, idle port */
    int          aud_handle;           /* the handle sceAudioOutOpen returned (0x2000000N on PS5 FW 7.61) */
    unsigned int aud_owner;            /* LPL_AUD_OWNER_* : which kind of image opened it */
    unsigned int aud_opens;            /* open calls this session (expected: exactly 1)      */
    unsigned int aud_open_fail;        /* open calls that failed (expected: 0)               */
    unsigned int aud_adopts;           /* images that took the open port over (expected: natives - 1) */
    unsigned int aud_closes;           /* close calls this session (expected: 1, at operator exit) */
    int          aud_last_close_rc;    /* the close's return value, verbatim                 */
    /* G5 AUTO-CYCLE harness record, 0x2F0..0x30F -- written ONCE by the shell at
       session start (all zero = harness off = the product behaviour). When
       auto_magic is valid the frontend drives itself through its OWN input path
       (a scripted pad word is substituted for an idle real pad: dashboard ->
       GBA page -> game (auto_done % games) -> Play; after auto_cycles launches
       it presses the exit chord), and the direct GBA consumer presses the
       return chord after auto_play_frames emulated frames. ANY real pad input
       cancels the harness in that image (auto_flags |= CANCELLED) and the
       operator has the console. Bounded: cycles <= LPL_AUTO_MAX_CYCLES. */
    unsigned int auto_magic;           /* LPL_AUTO_MAGIC when the harness is on */
    unsigned int auto_cycles;          /* launches to perform, then exit (<= LPL_AUTO_MAX_CYCLES) */
    unsigned int auto_dwell_ms;        /* frontend: ms to browse before acting on each entry */
    unsigned int auto_play_frames;     /* consumer: emulated frames to play before the return chord */
    unsigned int auto_done;            /* launches requested so far (frontend increments)      */
    unsigned int auto_flags;           /* LPL_AUTO_F_* (the stop reason lives here)            */
    unsigned int auto_mem_stop;        /* flexible bytes available when a memory safeguard stopped the harness (0 = none) */
    unsigned int auto_mem_prev;        /* flexible bytes available after the previous frontend's init (degradation check) */
    /* G3b universal neon-tracer record, 0x310..0x34F -- written by the frontend
       just before every FE_LAUNCH return and cleared by the consumer on the
       first valid gameplay frame. No virtual addresses: the consumer resolves
       its own framebuffers through plat_video_get_framebuffer(). The frontend
       leaves pristine splash in fb1 and the final dot stamp in fb0 before
       returning; the consumer stamps only fb0 during its hold, using fb1 as
       the pristine source for the undraw step. See launch_fx.h. */
    unsigned int   trc_magic;          /* LPL_TRACER_MAGIC when valid, 0 otherwise                */
    unsigned int   trc_flags;          /* LPL_TRACER_F_* -- active/abort                            */
    unsigned long long trc_start_us;   /* plat_time_us() at Play press                              */
    unsigned int   trc_cycle_us;       /* ping-pong period (nominal 1800000 = 1.8 s)                */
    unsigned short trc_path_x[4];      /* P0..P3 x in splash-plate pixels (0..1919)                 */
    unsigned short trc_path_y[4];      /* P0..P3 y in splash-plate pixels (0..1079)                 */
    unsigned int   trc_color_start;    /* ARGB32 for u=0 end of the gradient                        */
    unsigned int   trc_color_end;      /* ARGB32 for u=1 end of the gradient                        */
    unsigned short trc_last_cx;        /* last dot center x the frontend painted on fb0 (for undraw)*/
    unsigned short trc_last_cy;        /* last dot center y the frontend painted on fb0             */
    unsigned int   trc_reserved[4];    /* padding to 64 bytes                                        */
    /* GBA_USB_BIOS universal firmware record, 0x350..0x3EF (160 bytes).
     * Written by the frontend at startup after the shared firmware service
     * resolves a USB candidate. Read by consumer adapters that installed
     * a m3_bios_set_usb_source() callback (or any other adapter equivalent).
     * fw_system distinguishes which consumer the record is for so a future
     * launch of a different system does not pick up a stale previous record. */
    unsigned int   fw_magic;           /* LPL_FW_MAGIC when valid, 0 otherwise                       */
    unsigned int   fw_flags;           /* LPL_FW_F_* -- ready / rejected                              */
    unsigned int   fw_system;          /* LPL_SYS_* that the path belongs to                          */
    unsigned int   fw_size;            /* measured size of the USB candidate (0 if none)              */
    unsigned char  fw_b0;              /* byte 0 of the USB candidate                                 */
    unsigned char  fw_reject_code;     /* 0 ok, 1 size, 2 identity, 3 open/read fail                   */
    unsigned char  fw_pad[2];
    char           fw_path[128];       /* NUL-terminated absolute path chosen by the shared service    */
    unsigned char  fw_reserved[16];
    /* USB_STAGE3_WRITEPROBE filesystem capability record (0x3F4..0x3F8).
     * Carved out of the 8 bytes previously labelled `reserved1` -- backward
     * compatible: the old layout had zero bytes in this span, every consumer
     * ignores unknown reserved bytes, and the record remains zero on any
     * build that disables GUIREV2_USB_WRITE_PROBE. Future filesystem caps
     * (read-only reasons, free-space snapshot, write-latency ceiling) can
     * carve into the 4 remaining `reserved1` bytes without moving tail. */
    unsigned int fs_flags;             /* LPL_FS_F_* bitmap, 0 when the probe did not run */
    unsigned char reserved1[LPL_OFF_TAIL - LPL_OFF_FIRMWARE - 164 - 4];
    unsigned int tail;
};

/* 1 when the block carries an open, idle session audio port */
static inline int lpl_aud_valid(const struct lpl_block *b) {
    return b && b->aud_magic == LPL_AUD_MAGIC && b->aud_handle >= 0;
}

#define LPL_AUTO_MAGIC        0x31545541u  /* "AUT1" */
#define LPL_AUTO_MAX_CYCLES   40u
#define LPL_AUTO_F_CANCELLED  0x1u         /* real pad input seen: the harness stopped driving */
#define LPL_AUTO_F_NO_GAMES   0x2u         /* the GBA page had no games to launch              */
#define LPL_AUTO_F_FINISHED   0x4u         /* auto_cycles reached: the frontend pressed the exit chord */
/* FAIL-SAFES (G5): the harness never launches into a hand-off it cannot afford or
   after a lifecycle fault. Each stops further launches and ends the session by
   the exit chord; the reason stays in auto_flags and SHELL AUTO RESULT prints it. */
#define LPL_AUTO_F_LOW_MEMORY 0x8u         /* available flexible memory < LPL_AUTO_FLEX_FLOOR            */
#define LPL_AUTO_F_DEGRADING  0x10u        /* one cycle cost more than LPL_AUTO_FLEX_STEP_MAX              */
#define LPL_AUTO_F_LIFECYCLE  0x20u        /* the previous launch did not end cleanly / silent / BLOCKED   */
#define LPL_AUTO_F_STOPPED    (LPL_AUTO_F_LOW_MEMORY | LPL_AUTO_F_DEGRADING | LPL_AUTO_F_LIFECYCLE)
/* One GBA hand-off needs its 4 MiB arena + 1.9 MiB boot RW, and the frontend's
   return needs 1 MiB arena + 0.5 MiB boot RW: ~7.5 MiB. The floor is 16 MiB --
   more than twice that -- so the harness stops while a manual exit is still
   comfortably possible. The step limit catches a G4-style 10 MiB cycle loss. */
#define LPL_AUTO_FLEX_FLOOR    (16u << 20)
#define LPL_AUTO_FLEX_STEP_MAX (6u << 20)

/* ---- G3b neon tracer (0x310..0x34F) --------------------------------------
   Universal animation parameters shared from the frontend to any consumer
   that honours the launch-splash held frame. The frontend paints the dot on
   fb0 every splash frame, leaves pristine splash in fb1 right before the
   FE_LAUNCH return, and stamps one final dot on fb0. The consumer, inside
   its own held-splash loop, reads this record, restores fb0 under the last
   dot by memcpy'ing a small rectangle from fb1, stamps the new dot on fb0,
   and presents fb0. Clears trc_magic at the first valid gameplay frame.
   Ping-pong motion: period = trc_cycle_us, u = time mod period / period,
   triangle-wave the u to get smooth reverse at both endpoints, then
   smoothstep the triangle value to get the parametric t for the Bezier. */
#define LPL_TRACER_MAGIC       0x31435254u   /* "TRC1" */
#define LPL_TRACER_F_ACTIVE    0x1u          /* the frontend requests the tracer       */
#define LPL_TRACER_F_ABORT     0x2u          /* consumer could not start: stop + fade  */
#define LPL_TRACER_CYCLE_US    1800000u      /* 900 ms forward + 900 ms back (default) */
/* 1 when the block carries an active tracer request */
static inline int lpl_tracer_on(const struct lpl_block *b) {
    return b && b->trc_magic == LPL_TRACER_MAGIC && (b->trc_flags & LPL_TRACER_F_ACTIVE);
}

/* ---- GBA_USB_BIOS universal firmware record (0x350..0x3EF) ----------------
 * Frontend-populated; any consumer adapter whose bootstrap installs a
 * m3_bios_set_usb_source()-equivalent reads this record through the
 * luaport_fw_bridge_path() inline below and returns b->fw_path when valid
 * (match on fw_system) or NULL otherwise.
 *
 * The frontend writes the record EXACTLY ONCE at startup after the shared
 * firmware service resolves a candidate. It is read by the consumer at
 * BIOS-load time, which happens before any gameplay frame. */
#define LPL_FW_MAGIC         0x3157464Cu    /* "LFW1" -- Launcher-Firmware-1 */
#define LPL_FW_F_READY       0x1u           /* path validated by the shared service */
#define LPL_FW_F_REJECTED    0x2u           /* candidate reached but failed validation (diagnostic) */

static inline int lpl_fw_valid(const struct lpl_block *b, unsigned int system) {
    if (!b || b->fw_magic != LPL_FW_MAGIC) return 0;
    if ((b->fw_flags & LPL_FW_F_READY) == 0) return 0;
    if (b->fw_system != system) return 0;
    if (b->fw_path[0] == 0) return 0;
    return 1;
}
/* Returns a NUL-terminated absolute path to the shared-service-resolved USB
 * firmware for `system`, or NULL when nothing is installed / nothing matches. */
static inline const char *luaport_fw_bridge_path(const struct lpl_block *b, unsigned int system) {
    return lpl_fw_valid(b, system) ? b->fw_path : (const char *)0;
}

/* ---- USB_STAGE3_WRITEPROBE filesystem capability flags (0x3F4..0x3F8) ------
 * One-shot, diagnostic-only write-capability probe result published by the
 * frontend. Bit layout:
 *   PROBED           always set when the probe actually ran this boot
 *   WRITABLE         set only when the full round-trip (create+write+fsync+
 *                    reopen+readback+unlink) succeeded; absence means USB is
 *                    NOT confirmed writable
 *   PROBE_SKIP       set when the probe code resolved but was skipped (no USB
 *                    mount, syscall resolution failed, or compile-time gate
 *                    disabled); diagnostic only
 *   FAIL_*           at most one of the FAIL_* bits may be set together with
 *                    PROBED; the bit names the stage that refused. The
 *                    unlink-failed case does NOT set WRITABLE since
 *                    reversibility was not proven.
 * Older consumers never read this field and are byte-compatible. */
#define LPL_FS_F_USB_PROBED           0x00000001u
#define LPL_FS_F_USB_WRITABLE         0x00000002u
#define LPL_FS_F_USB_PROBE_SKIP       0x00000004u
#define LPL_FS_F_USB_PROBE_FAIL_OPEN     0x00000010u
#define LPL_FS_F_USB_PROBE_FAIL_WRITE    0x00000020u
#define LPL_FS_F_USB_PROBE_FAIL_FSYNC    0x00000040u
#define LPL_FS_F_USB_PROBE_FAIL_READ     0x00000080u
#define LPL_FS_F_USB_PROBE_FAIL_CMP      0x00000100u
#define LPL_FS_F_USB_PROBE_FAIL_UNLINK   0x00000200u
#define LPL_FS_F_USB_PROBE_FAIL_EEXIST   0x00000400u
#define LPL_FS_F_USB_PROBE_FAIL_MASK     0x000007F0u

static inline int lpl_usb_writable(const struct lpl_block *b) {
    return b && (b->fs_flags & LPL_FS_F_USB_WRITABLE) != 0u
             && (b->fs_flags & LPL_FS_F_USB_PROBED)   != 0u;
}
/* 1 when the harness is on and still driving (not cancelled, not finished, not stopped) */
static inline int lpl_auto_on(const struct lpl_block *b) {
    return b && b->auto_magic == LPL_AUTO_MAGIC && b->auto_cycles > 0u && b->auto_cycles <= LPL_AUTO_MAX_CYCLES
           && !(b->auto_flags & (LPL_AUTO_F_CANCELLED | LPL_AUTO_F_NO_GAMES | LPL_AUTO_F_STOPPED));
}

_Static_assert(sizeof(struct lpl_block) == LPL_SIZE, "lpl_block size");
_Static_assert(__builtin_offsetof(struct lpl_block, ctx) == LPL_OFF_CTX, "lpl ctx");
_Static_assert(__builtin_offsetof(struct lpl_block, shell_flags) == LPL_OFF_SHELL_FLAGS, "lpl shell_flags");
_Static_assert(__builtin_offsetof(struct lpl_block, res_session) == LPL_OFF_RES_SESSION, "lpl res_session");
_Static_assert(__builtin_offsetof(struct lpl_block, launches) == LPL_OFF_LAUNCHES, "lpl launches");
_Static_assert(__builtin_offsetof(struct lpl_block, path) == LPL_OFF_PATH, "lpl path");
_Static_assert(__builtin_offsetof(struct lpl_block, title) == LPL_OFF_TITLE, "lpl title");
_Static_assert(__builtin_offsetof(struct lpl_block, req_flags) == LPL_OFF_REQ_FLAGS, "lpl req_flags");
_Static_assert(__builtin_offsetof(struct lpl_block, aud_magic) == LPL_OFF_AUD, "lpl aud record");
_Static_assert(__builtin_offsetof(struct lpl_block, aud_last_close_rc) == LPL_OFF_AUD + 28, "lpl aud record size");
_Static_assert(__builtin_offsetof(struct lpl_block, auto_magic) == LPL_OFF_AUTO, "lpl auto record");
_Static_assert(__builtin_offsetof(struct lpl_block, auto_mem_stop) == LPL_OFF_AUTO + 24, "lpl auto record size");
_Static_assert(__builtin_offsetof(struct lpl_block, auto_mem_prev) == LPL_OFF_AUTO + 28, "lpl auto record size");
_Static_assert(__builtin_offsetof(struct lpl_block, trc_magic) == LPL_OFF_TRACER, "lpl tracer record");
_Static_assert(__builtin_offsetof(struct lpl_block, trc_reserved) == LPL_OFF_TRACER + 48, "lpl tracer offset");
_Static_assert(__builtin_offsetof(struct lpl_block, fw_magic) == LPL_OFF_FIRMWARE, "lpl firmware record");
_Static_assert(__builtin_offsetof(struct lpl_block, fw_reserved) == LPL_OFF_FIRMWARE + 148, "lpl firmware record size");
_Static_assert(__builtin_offsetof(struct lpl_block, fs_flags) == LPL_OFF_FS_CAPS, "lpl fs_flags offset");
_Static_assert(__builtin_offsetof(struct lpl_block, tail) == LPL_OFF_TAIL, "lpl tail");

static inline unsigned int lpl_fnv32(const char *s, unsigned int cap) {
    unsigned int h = 0x811C9DC5u, i = 0;
    for (;;) { unsigned char c = (unsigned char)s[i]; h = (h ^ c) * 0x01000193u; if (!c || ++i >= cap) break; }
    return h;
}

/* 1 when the block is well-formed (frame only; says nothing about the request) */
static inline int lpl_frame_ok(const struct lpl_block *b) {
    return b && b->magic == LPL_MAGIC && b->version == LPL_VERSION && b->size == LPL_SIZE && b->tail == LPL_TAIL;
}

/* 1 when the block carries a valid launch request for `system` */
static inline int lpl_request_ok(const struct lpl_block *b, unsigned int system) {
    unsigned int i;
    if (!lpl_frame_ok(b) || b->action != LPL_ACT_LAUNCH || b->system != system) return 0;
    for (i = 0; i < LPL_PATH_MAX && b->path[i]; i++) { }
    if (i == 0 || i >= LPL_PATH_MAX) return 0;                 /* empty or unterminated */
    return b->req_check == lpl_fnv32(b->path, LPL_PATH_MAX);
}

#endif
