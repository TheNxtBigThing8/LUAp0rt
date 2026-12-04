/* ==========================================================================
 * LUAp0rt GUI — frontend main entry (REV3.12r3: memory budget -- art table pool 128 KiB, default-box slots sized to the largest front, DMEM summary after the tile plates; REV3.12r2: hero buffers are the 760 hero rows only (run 1 found the 96 MiB direct block short by one plate); REV3.12r: hero plates composed on the loader thread -- no render-thread compose on any frame, pointer-swap finish;
 * present-stall probe, halo timer, orbit angle cache experiment; REV3.12q: 10-s division-free orbit, smoothstep halo drawn over the reflection,
 * corner-only fine band, row-pair hero compose; REV3.12p: hero composed straight from the plate (no double write, 64-bit
 * 2x2 stores), late suspension deferred to the first settled frame, rotating orbit light on the selected halo,
 * anti-aliased picker corners/rim, SNES black-box and GBA metallic-band fallbacks; REV3.12o addendum: page header composited ABOVE the hero layer with text
 * shadows, shelf scissored at the info panel, dark subtle case sides; REV3.12o: hero crossfades start only after 350 ms of navigation idleness,
 * are suspended on the next press (previous hero restored / latest hero finished in one frame), coalesced to the
 * latest selection, instrumented; REV3.12n: fades by dimming (opaque path), hero crossfade retired at the
 * dashboard switch, nearest-first capped spine bakes with side mirroring, feathered hero plate edge, longer selected
 * reflection, distance dimming, darker sides; REV3.12m: richer baked tile faces, stronger Recent Games presence,
 * grey-field fallback packaging, continuation spines; REV3.12l: default-box fronts baked on the loader thread behind a
 * cheap stand-in, 12-slot cache with ring-5 prefetch, shared bake budget, bake statistics; REV3.12k: baked showroom tile faces (lights, pooling, contact
 * shadow), stronger floor reflections, packaging-style default fronts, spine bake cap; REV3.12j: baked dashboard tile plates + folded sheen,
 * slow-frame instrumentation, authentic continuous spines; REV3.12i addendum: repainted system-picker art pack,
 * retail spine refinement (cap mark, printed title label, plastic/cardboard profiles);
 * REV3.12i = REV3.12h + additive 2x2 rounded halo
 * (page + dashboard), default retail boxes for games without artwork, glass tile polish,
 * Recent Games reflections; REV3.12h = REV3.12g + straight-on selection,
 * bolder silhouette halo, bottom Recent Games section; REV3.12g = REV3.12f + constructed retail
 * spines, soft silhouette halo, depth-ordered painter (flicker fix), softer gloss;
 * REV3.12f = REV3.12e + fixed cool pulsing
 * selection glow, deeper media, nine visible cases, reference dots, stronger
 * reflections; REV3.12e = REV3.12d + symmetric framing
 * shelf (right side mirrored toward the selection), neon selection glow in
 * the artwork's dominant colour, lower-third reflections; REV3.12d = REV3.12c + right-side cases
 * turned inward (more cover visible), sweep post-pass, baked static header
 * and legends; REV3.12c = REV3.12b + coherent camera
 * projection and shelf alignment, slow eased gloss, rounded tile outlines,
 * printed-box placeholders; REV3.12b = REV3.12 + crossfade blended
 * per 2x2 block, region bake, plain far cases; REV3.12 = REV3.11h + physical media on
 * the shelf (thickness, spine shading, bevels, sheen, light sweep, contact
 * shadows) and the glass dashboard (gradient cards, neon focus, floor
 * reflections, screenshot library strip))
 *
 * Hardware-proven baseline preserved verbatim from REV3.7..3.9: boot
 * preamble, shim init, video/pad/audio bring-up, shadow render target,
 * input handling with hold-to-repeat, PERF sampler, CHORD exit, shutdown.
 *
 * V2 stage 1 (this file + assets.c + audio_mix.c + tools/mkassets.py):
 *   - luaport_assets.pak (uploaded to /temp0 with the frozen upload.py) is
 *     read once into cached RAM: proportional Ubuntu Sans atlases, drawn
 *     console artwork with baked shadows/glows, a 960x540 backdrop plate,
 *     synthesized SFX and an original ambient loop.
 *   - Typography: every label goes through ui_text(), which uses the atlas
 *     fonts when the pack is present and the 8x16 bitmap otherwise.
 *   - Tiles blit the artwork (1:1 fast path; bilinear when focused/scaled).
 *   - Audio: tick / confirm / back / whoosh on navigation, ambient loop,
 *     independent music/SFX volume + mute from the submenu "Audio" row,
 *     mixed on a dedicated thread; stopped before the port is closed.
 *   - Everything degrades to the REV3.9 drawn visuals (and silence) when
 *     the pack is absent, and says so on the UDP log.
 *
 * Animated background (anim.c): flowing light ribbons, breathing nebula,
 * twinkling stars and floating particles are drawn into the cached shadow
 * buffer right after the baked-backdrop copy, i.e. behind everything. A
 * CPU-budget governor (ANIM_CPU_BUDGET_US) steps the quality tier down if a
 * 60-frame window spends more than the budget on the CPU side, and logs it.
 *
 * Honesty rules kept: installed status from g_consumers[].available; library
 * content only from library_scan_sources(); no invented metadata or art.
 * SPDX: original work.
 * ========================================================================== */

#include "../../../native/include/luap0rt_gui.h"
#include "font_atlas.h"
#include "library.h"
#include "assets.h"
#include "audio_mix.h"
#include "anim.h"
#include "fog.h"
#include "dmem.h"
#include "art_cache.h"
#include "flow3d.h"
#include "spine.h"
#include "usbmount.h"
#include "rom_storage.h"
#include "save_storage.h"
#include "gba_save_inventory.h"
#include "gba_save_session.h"
#include "gba_save_session_live.h"
#include "gba_save_session_persist.h"
#include "gba_save_mirror_eligibility.h"
#include "save_pair_publish.h"
#include "rom_fnv_probe.h"
#include "gba_rom_fnv_probe.h"
#include "rom_fnv_probe_persist.h"
#ifndef GUIREV2_REAL_MIRROR_WRITER_IMPL
#  define GUIREV2_REAL_MIRROR_WRITER_IMPL 0
#endif
/* Unconditionally pull in the authority header so the compile-time
 * #error gate (AUTHORITY=1 without IMPL=1 + ACK=1) always fires, even
 * in builds where the writer TU is NOT linked. Any attempt to turn
 * AUTHORITY on at build time fails compile regardless of
 * REAL_MIRROR_WRITER. */
#include "save_pair_writer_authority.h"
#if GUIREV2_REAL_MIRROR_WRITER_IMPL
#  include "save_pair_mirror_write.h"
#endif
#if GUIREV2_REAL_MIRROR_WRITER_AUTHORITY != 0
/* R3W MF1 (2026-11-22): writer-ENABLED builds only. The approved-identity + destination gate in front of the
 * unchanged R3 writer (save_pair_mirror_gate.h); an AUTHORITY=1 build without one approved cartridge does not compile. */
#  include "save_pair_mirror_gate.h"
static luaport_save_pair_mirror_gate_t g_mirror_gate;
#endif
/* U1 MIRROR_CORE BEGIN */
#ifndef GUIREV2_MIRROR_CORE
#  define GUIREV2_MIRROR_CORE 0
#endif
#if GUIREV2_MIRROR_CORE
#  if GUIREV2_REAL_MIRROR_WRITER_IMPL
#    error "MIRROR_CORE=1 replaces the R3 writer: build with REAL_MIRROR_WRITER=0"
#  endif
#  include "save_mirror_core.h"
#  include "gba_save_mirror_adapter.h"
#endif
/* U1 MIRROR_CORE END */
/* S1 MIRROR_SNES BEGIN */
#ifndef GUIREV2_MIRROR_SNES
#  define GUIREV2_MIRROR_SNES 0
#endif
#if GUIREV2_MIRROR_SNES
#  if !GUIREV2_MIRROR_CORE
#    error "MIRROR_SNES=1 requires MIRROR_CORE=1"
#  endif
#  include "snes_save_mirror_adapter.h"
#endif
/* S1 MIRROR_SNES END */
/* V1_C4 BEGIN (S4) */
#ifndef GUIREV2_V1C4_S4
#  define GUIREV2_V1C4_S4 0
#endif
#if GUIREV2_V1C4_S4
#  if !GUIREV2_MIRROR_CORE || !GUIREV2_MIRROR_SNES || !GUIREV2_N64_FRONTEND
#    error "V1C4_S4=1 requires MIRROR_CORE=1, MIRROR_SNES=1 and N64_FRONTEND=1 (lpl_handoff.h)"
#  endif
#  include "save_first_copy.h"   /* V1_C4 S4: first-copy USB backup of an existing GBA / SNES save */
#endif
/* V1_C4 END */
/* USB1 MIRROR_PS1 BEGIN */
#ifndef GUIREV2_MIRROR_PS1
#  define GUIREV2_MIRROR_PS1 0
#endif
#if GUIREV2_MIRROR_PS1
#  if !GUIREV2_MIRROR_CORE || !GUIREV2_PS1_FRONTEND
#    error "MIRROR_PS1=1 requires MIRROR_CORE=1 and PS1_FRONTEND=1"
#  endif
#  include "psx_save_mirror_adapter.h"
#endif
/* USB1 MIRROR_PS1 END */
#include "luaport_launch.h"
#include "luaport_audio_ext.h"   /* G4: session audio port adopt/detach + close ledger */
#include "luaport_flex.h"        /* G5: byte-exact flexible-memory probes at the lifecycle boundaries */
#include "launch_fx.h"
#include "ui_logic.h"         /* FRONTEND_ACTIVE UI polish: pure, host-tested decision logic */
#include "fx_simd.h"          /* C4: SSE2 launch-transition kernels */
/* N64FE BACKEND BEGIN headers */
#if GUIREV2_N64_FRONTEND
#if !GUIREV2_PS1_FRONTEND
#  error "N64_FRONTEND=1 requires PS1_FRONTEND=1"
#endif
#include "fe_gfx_settings.h"      /* per-game graphics settings (Internal Resolution, Integer Scaling) */
#include "lpl_handoff.h"          /* the N64 consumer hands its save id over at launch-block offset 0x340 */
#include "fe_n64_card.h"          /* Fable: the N64 row's visual values */
#if GUIREV2_MIRROR_CORE
#  define GUIREV2_MIRROR_N64 1
#  include "n64_save_mirror_adapter.h"
static unsigned char g_n64_save_buf[LPN6A_SAVE_BYTES];   /* one N64 save (296,960 B), read-only source of the backup */
#endif
_Static_assert(LPL_OFF_CONS_SAVE_ID + LPL_CONS_SAVE_ID_BYTES <= sizeof(struct lpl_block), "save id slot inside the launch block");
_Static_assert(FE_GFX_SYS_N64 == 3u && FE_GFX_SYS_PS1 == 2u, "graphics settings: consumer indices");
#endif
/* N64FE BACKEND END */

/* G4: the operator-exit close probe (two open/close pairs after the real close,
 * every result logged). Diagnostic build = 1. Set to 0 once the hardware log
 * has answered whether a close frees its port in this process. */
#ifndef GUIREV2_AUDIO_CLOSE_PROBE
#define GUIREV2_AUDIO_CLOSE_PROBE 1
#endif
#ifndef GUIREV2_UI_BUILD_TAG
#define GUIREV2_UI_BUILD_TAG "FRONTEND_ACTIVE_DEV"
#endif

/* Every bitmap-text call in this file goes through the clipped renderer
 * (font_atlas.c, review R1). */
extern void gui_font_draw_clip(unsigned int *fb, int pitch, int fb_h, int x, int y,
                               const char *s, unsigned int color_argb, int scale);
#define gui_font_draw(fb_, p_, x_, y_, s_, c_, sc_) \
        gui_font_draw_clip((fb_), (p_), SCR_H, (x_), (y_), (s_), (c_), (sc_))

#include "../../../../LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/core.h"
#include "../../../../LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/platform.h"
#include "../../../../LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/audio.h"
#include "../../../../LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/shim.h"
#include <stdio.h>
#include "../../../../LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/boot.inc"

#define GUIREV2_ARENA_SIZE    (1 * 1024 * 1024)
#define GUIREV2_DMEM_BYTES    (102ull << 20)    /* music pack + shadow + bgcache + plates + art + hero slots; UI-06: +6 MiB library pool */
#define GUIREV2_LIB_POOL_BYTES (6ull << 20)      /* UI-06: every system's library index (48 B/game + its file name): a byte budget, not a game count */
#define GUIREV2_HERO_SLOTS    3
#define GUIREV2_HERO_SLOT_BYTES (665u * 380u * 4u)      /* hero plate 665x380 ARGB, drawn 2x */
#define HERO_W 665
#define HERO_H 380
#define HERO_PLATE_ROWS (HERO_H * 2)                                   /* REV3.12r2: hero buffers hold only the rows the hero can cover; rows below come from the page plate */
#define HERO_PLATE_BYTES ((u64)SCR_W * (u64)HERO_PLATE_ROWS * 4ull)
#define GUIREV2_SHADOW_BYTES  ((u64)SCR_W * (u64)SCR_H * 4ull)
#ifndef GUIREV2_MOUNT_PROBE
#define GUIREV2_MOUNT_PROBE 0
#endif
#ifndef GUIREV2_USB_MOUNT_ENABLE
#define GUIREV2_USB_MOUNT_ENABLE 0 /* opt-in test build, not enabled on rollback */
#endif
#ifndef GUIREV2_USB_WRITE_PROBE
/* USB_STAGE3: one-shot, diagnostic-only write-capability probe. Opt-in,
 * compile-time gated. Default 1 in this candidate; set to 0 for a build
 * that must NOT touch /luaport_usb with writes at all. */
#define GUIREV2_USB_WRITE_PROBE 1
#endif
#ifndef GUIREV2_USB_SAVES_SELFTEST
/* USB_SAVES_STAGE1: disposable save-pipeline self-test. Default OFF so
 * this candidate behaves identically to USB_STAGE3_WRITEPROBE for the
 * operator; build with -DGUIREV2_USB_SAVES_SELFTEST=1 when running a
 * bounded hardware fixture against /luaport_usb/saves/_selftest/. */
#define GUIREV2_USB_SAVES_SELFTEST 0
#endif
#ifndef GUIREV2_USB_SAVES_RECOVERY_SELFTEST
/* USB_SAVES_STAGE3_RECOVERY: disposable interrupted-save recovery self-
 * test. Default OFF; build with -DGUIREV2_USB_SAVES_RECOVERY_SELFTEST=1
 * to run the four-scenario recovery pipeline against
 *   /luaport_usb/saves/_selftest/<nonce_hex>/recovery.bin
 * in addition to the STAGE1 selftest. Universal API only. */
#define GUIREV2_USB_SAVES_RECOVERY_SELFTEST 0
#endif
#ifndef GUIREV2_GBA_SAVE_INVENTORY
/* Universal save integration PHASE 1 (read-only GBA save inventory
 * + USB-mirror compatibility diagnostic). Default OFF; build with
 * -DGUIREV2_GBA_SAVE_INVENTORY=1 to emit a single UDP banner after
 * the STAGE3 banners. The probe is strictly read-only; it never
 * mounts anything RW, never writes to /savedata0, and never writes
 * to /luaport_usb. See native/apps/guirev2/gba_save_inventory.h for
 * the full safety contract. */
#define GUIREV2_GBA_SAVE_INVENTORY 0
#endif
#ifndef GUIREV2_GBA_SAVE_MIRROR_SELFTEST
/* Universal save integration PHASE 2 (disposable pair-aware mirror
 * selftest). Default OFF; build with -DGUIREV2_GBA_SAVE_MIRROR_SELFTEST=1
 * to exercise USB mirror writes + backup rotation + restoration +
 * idempotency on a (battery.sav, battery.hdr) PAIR under
 *   /luaport_usb/saves/_mirror_selftest/<nonce_hex>/battery.{sav,hdr}
 * Never touches /savedata0. Never touches /luaport_usb/saves/gba/*.
 * See save_storage.h for the seven-scenario contract. */
#define GUIREV2_GBA_SAVE_MIRROR_SELFTEST 0
#endif
#ifndef GUIREV2_GBA_SAVE_SESSION_SELFTEST
/* Universal save integration PHASE 3A (real-save integration BRIDGE).
 * Pure-RAM selftest of the post-session trigger classifier. No file
 * I/O; no USB mount needed; safe on any build. */
#define GUIREV2_GBA_SAVE_SESSION_SELFTEST 0
#endif
#ifndef GUIREV2_GBA_SAVE_SESSION_LIVE
/* Universal save integration PHASE 3B0 (real-session observer). Arms the
 * launch block's frontend-owned ctx[3] with a Phase-1 inventory digest
 * right before LPL_ACT_LAUNCH; on return, compares the before-digest
 * against this boot's Phase-1 inventory and prints a GBA SAVE SESSION
 * LIVE banner with a conservative, fail-closed verdict. Pure RAM; no
 * real GBA save writes; no /savedata0 modification; no USB save
 * redirection. Transitively requires GBA_SAVE_INVENTORY=1 (and thus
 * USB_ROM_MOUNT=1) because the observer reuses this frontend's Phase-1
 * snapshot as the after-inventory. */
#define GUIREV2_GBA_SAVE_SESSION_LIVE 0
#endif
#ifndef GUIREV2_GBA_SAVE_SESSION_PERSIST
/* Universal save integration PHASE 3B1 (per-game save-session persistence
 * & identification). ADDS a bounded side-file at
 * /luaport_usb/saves/_sessobs/0000000000000000/current.bin carrying
 * per-row fingerprints across the launch/return boundary, then matches
 * BEFORE/AFTER entries by stable universal_id (not directory enumeration
 * order) and reports the specific universal_id that changed when
 * identity is unambiguous. Requires GBA_SAVE_SESSION_LIVE=1 (reuses the
 * Phase 3B0 ctx[3] sentinel) + GBA_SAVE_INVENTORY=1 (reuses Phase-1 rows)
 * + USB_ROM_MOUNT=1 (writes via the universal save_storage reserved-
 * label pipeline). Writes NO real GBA saves; writes NO
 * /luaport_usb/saves/gba/* paths. */
#define GUIREV2_GBA_SAVE_SESSION_PERSIST 0
#endif
#ifndef GUIREV2_GBA_SAVE_MIRROR_ELIGIBILITY
/* Universal save-mirror integration PHASE 3C0: read-only eligibility
 * gate. Evaluates whether a just-observed session's single changed save
 * pair would qualify for a FUTURE protected USB mirror. The gate NEVER
 * writes a real save byte -- banner reports verdict / reason only.
 * Requires GBA_SAVE_SESSION_PERSIST=1 (consumes Phase 3B1 PERSIST
 * OBSERVE), transitively Phase 3B0 LIVE + Phase 1 inventory + USB mount.
 * Default 0. */
#define GUIREV2_GBA_SAVE_MIRROR_ELIGIBILITY 0
#endif
#ifndef GUIREV2_GBA_SAVE_PAIR_SELFTEST
/* Phase 3C2: disposable universal save-pair publication + 13-scenario
 * selftest. Writes SYNTHETIC data only under /luaport_usb/saves/
 * _mirror_selftest/<nonce>/; cleans up every file this call creates.
 * Default 0. Requires USB_ROM_MOUNT=1. */
#define GUIREV2_GBA_SAVE_PAIR_SELFTEST 0
#endif
#ifndef GUIREV2_GBA_SAVE_MIRROR_ROM_FNV_PROBE
/* Phase 3D0.5 (closes R-01): optional READ-ONLY, DIAGNOSTIC-ONLY
 * frontend-side ROM-fingerprint probe. When 1, every GBA launch arms
 * an independent FNV-1a 32 computation over the selected USB ROM file
 * under the pinned consumer's hashing contract (32 KiB rounding, 0xFF
 * padding, 1 MiB cap, FNV-1a 32 seed 2166136261, prime 16777619), and
 * every clean return emits a `ROM FNV PROBE` UDP banner reporting the
 * three-way comparison frontend_rom_fnv vs native_id_rom_fnv vs
 * header_rom_fnv (observed). The probe NEVER writes, renames, unlinks
 * or mounts anything; `mirror_write_enabled` stays hard-coded 0.
 * Default 0. Requires GBA_SAVE_MIRROR_ELIGIBILITY=1 (consumes its
 * expected/observed rom_fnv fields). */
#define GUIREV2_GBA_SAVE_MIRROR_ROM_FNV_PROBE 0
#endif

/* MOUNT GUARD (STAGE3_RECOVERY MOUNT_FIX, 2026-11-14):
 *
 * Any USB_SAVES selftest (STAGE1 write round-trip, STAGE3_RECOVERY
 * interrupted-commit arms) OR the GBA_SAVE_INVENTORY probe REQUIRES
 * USB mounting to be compiled in. The STAGE3_RECOVERY candidate shipped
 * once with USB_ROM_MOUNT=0 by default, causing on-hardware
 * `luaport_storage_usb_root()` to return NULL, which surfaces as
 * `status=-2 (LPS_ERR_MOUNT)` and `scenarios=0/0` in the UDP banner.
 * That failure mode was not a bug in the recovery pipeline -- it was a
 * silent build configuration mistake. This #error turns the mistake
 * into a compile-time refusal so no future USB hardware candidate can
 * ship with mounting disabled while a save selftest or the inventory
 * probe expects USB to be mounted. The INVENTORY probe needs the mount
 * to cross-check USB mirrors; its /savedata0 side works regardless.
 *
 * Correct build invocations:
 *   make SAVES_SELFTEST=1 SAVES_RECOVERY_SELFTEST=1 USB_ROM_MOUNT=1
 *   make GBA_SAVE_INVENTORY=1                       USB_ROM_MOUNT=1
 *   make SAVES_SELFTEST=1                           USB_ROM_MOUNT=1
 *
 * Passing any of SAVES_* / GBA_SAVE_INVENTORY without USB_ROM_MOUNT=1
 * is refused here. */
#if (GUIREV2_USB_SAVES_SELFTEST       || \
     GUIREV2_USB_SAVES_RECOVERY_SELFTEST || \
     GUIREV2_GBA_SAVE_INVENTORY         || \
     GUIREV2_GBA_SAVE_MIRROR_SELFTEST) && \
    !GUIREV2_USB_MOUNT_ENABLE
#  error "USB_ROM_MOUNT=1 is required when GUIREV2_USB_SAVES_SELFTEST, GUIREV2_USB_SAVES_RECOVERY_SELFTEST, GUIREV2_GBA_SAVE_INVENTORY, or GUIREV2_GBA_SAVE_MIRROR_SELFTEST is enabled -- otherwise /luaport_usb is not mounted and the probe will not reach its USB-side writes."
#endif
/* Phase 3B0 LIVE observer reuses the Phase-1 inventory as its after-
 * snapshot, so it transitively needs the INVENTORY probe on. Compile-
 * time #error rather than silent fallback: a LIVE build with no
 * inventory would only ever report INCONCLUSIVE and the operator
 * banner would look like a failure. */
#if GUIREV2_GBA_SAVE_SESSION_LIVE && !GUIREV2_GBA_SAVE_INVENTORY
#  error "GUIREV2_GBA_SAVE_SESSION_LIVE=1 requires GUIREV2_GBA_SAVE_INVENTORY=1 (the live observer reuses the Phase-1 inventory snapshot as the after-side)."
#endif
/* Phase 3B1 (per-game persistence) needs Phase 3B0 ON (ctx[3] sentinel),
 * Phase-1 inventory ON (fingerprint source), and the USB mount ON (side-
 * file writes land under /luaport_usb/saves/_sessobs/). Compile-time
 * #error so a mis-configured build cannot ship silently. */
#if GUIREV2_GBA_SAVE_SESSION_PERSIST && !GUIREV2_GBA_SAVE_SESSION_LIVE
#  error "GUIREV2_GBA_SAVE_SESSION_PERSIST=1 requires GUIREV2_GBA_SAVE_SESSION_LIVE=1 (Phase 3B1 reuses Phase 3B0's ctx[3] sentinel for arm handoff + stale-detection)."
#endif
#if GUIREV2_GBA_SAVE_SESSION_PERSIST && !GUIREV2_GBA_SAVE_INVENTORY
#  error "GUIREV2_GBA_SAVE_SESSION_PERSIST=1 requires GUIREV2_GBA_SAVE_INVENTORY=1 (Phase 3B1 builds fingerprints from the Phase-1 inventory)."
#endif
#if GUIREV2_GBA_SAVE_SESSION_PERSIST && !GUIREV2_USB_MOUNT_ENABLE
#  error "GUIREV2_GBA_SAVE_SESSION_PERSIST=1 requires USB_ROM_MOUNT=1 (the side-file lives under /luaport_usb/saves/_sessobs/)."
#endif
/* Phase 3C0 (mirror eligibility gate) depends on Phase 3B1 + transitively
 * everything Phase 3B1 depends on. Compile-time #error prevents silent
 * misconfiguration. */
#if GUIREV2_GBA_SAVE_MIRROR_ELIGIBILITY && !GUIREV2_GBA_SAVE_SESSION_PERSIST
#  error "GUIREV2_GBA_SAVE_MIRROR_ELIGIBILITY=1 requires GUIREV2_GBA_SAVE_SESSION_PERSIST=1 (Phase 3C0 consumes Phase 3B1 PERSIST OBSERVE)."
#endif
#if GUIREV2_GBA_SAVE_MIRROR_ELIGIBILITY && !GUIREV2_GBA_SAVE_SESSION_LIVE
#  error "GUIREV2_GBA_SAVE_MIRROR_ELIGIBILITY=1 requires GUIREV2_GBA_SAVE_SESSION_LIVE=1 (Phase 3C0 consumes Phase 3B0 LIVE record)."
#endif
#if GUIREV2_GBA_SAVE_MIRROR_ELIGIBILITY && !GUIREV2_GBA_SAVE_INVENTORY
#  error "GUIREV2_GBA_SAVE_MIRROR_ELIGIBILITY=1 requires GUIREV2_GBA_SAVE_INVENTORY=1 (Phase 3C0 re-runs Phase-1 to revalidate)."
#endif
#if GUIREV2_GBA_SAVE_MIRROR_ELIGIBILITY && !GUIREV2_USB_MOUNT_ENABLE
#  error "GUIREV2_GBA_SAVE_MIRROR_ELIGIBILITY=1 requires USB_ROM_MOUNT=1 (the mirror-conflict probe lives under /luaport_usb/saves/gba/)."
#endif
/* Phase 3C2: GBA_SAVE_PAIR_SELFTEST writes disposable synthetic data
 * under /luaport_usb/saves/_mirror_selftest/<nonce>/ via the universal
 * save_storage reserved-label pipeline; a missing USB mount means the
 * writes land in the wrong namespace. */
#if GUIREV2_GBA_SAVE_PAIR_SELFTEST && !GUIREV2_USB_MOUNT_ENABLE
#  error "GUIREV2_GBA_SAVE_PAIR_SELFTEST=1 requires USB_ROM_MOUNT=1 (the fixture subtree lives under /luaport_usb/saves/_mirror_selftest/)."
#endif
/* Phase 3D0.5 (ROM FNV probe) consumes the ELIGIBILITY record's
 * expected_rom_fnv (from GBA-ID[5..12]) + observed_rom_fnv (from the
 * .hdr header's rom_fnv field) for the three-way compare. A build that
 * enables the probe without eligibility would have no header-side
 * reference to compare against, so a disabled banner would print
 * `UNAVAILABLE_HDR` every time. #error turns the misconfiguration into
 * a compile-time refusal. The probe itself is READ-ONLY (sceKernelOpen
 * with O_RDONLY, no write surface) but its diagnostic value relies on
 * the eligibility record. */
#if GUIREV2_GBA_SAVE_MIRROR_ROM_FNV_PROBE && !GUIREV2_GBA_SAVE_MIRROR_ELIGIBILITY
#  error "GUIREV2_GBA_SAVE_MIRROR_ROM_FNV_PROBE=1 requires GUIREV2_GBA_SAVE_MIRROR_ELIGIBILITY=1 (Phase 3D0.5 three-way compare consumes expected_rom_fnv + observed_rom_fnv from the ELIGIBILITY record)."
#endif
#if GUIREV2_GBA_SAVE_MIRROR_ROM_FNV_PROBE && !GUIREV2_USB_MOUNT_ENABLE
#  error "GUIREV2_GBA_SAVE_MIRROR_ROM_FNV_PROBE=1 requires USB_ROM_MOUNT=1 (the probe reads ROM files from /luaport_usb/roms/)."
#endif
#define GUIREV2_ASSET_PATH    "/temp0/luaport_assets.pak"
#define GUIREV2_ART_PREFIX    "/temp0/luaport_art_"         /* REV3.11c: + <sys>.pak, from tools/luaport_sync.py */
#define GUIREV2_ART_SLOTS     24
#define GUIREV2_ART_SLOT_BYTES (480u * 1024u)            /* >= 400x300x4 and 380x270x4 and 330x330x4 */
#define GUIREV2_ART_TABLE_BYTES (1024u * 1024u)          /* C4R1: compact sorted index (20 B per image) + catalogs (256 B per game) of all systems: ~3,100 games with box+snap+title+hero; was 128 KiB (~290 games) */
#define GUIREV2_ART_TABLE_BYTES_C3 (128u * 1024u)           /* entry tables + catalogs of all systems (REV3.12r3: was 512 KiB; GBA + SNES packs use 19,648 B; a pack that does not fit is refused with an ART: log line, never overrun) */

#define GUIREV2_ST_NO_MMAP      -600
#define GUIREV2_ST_BOOT_FAILED  -601
#define GUIREV2_ST_NO_ARENA     -602

extern void gui_draw_panel(fb_t *fb, int x, int y, int w, int h,
                           int radius, uint32_t fill_argb, uint32_t edge_argb);
extern void gui_draw_glow(fb_t *fb, int cx, int cy, int radius_px,
                          uint32_t inner_argb, uint32_t outer_argb);
extern int32_t gui_ease_out_back(int32_t t_q8);

/* ---------------------------------------------------------------- state ---- */

/* REV3.11: consumer capability flags. HONEST by construction: a row of the
 * consumer menu is only functional when its flag is set; nothing has
 * CAP_LAUNCH until adapter launch dispatch exists and is validated. */
#define CAP_BROWSE   0x01u
#define CAP_RECENT   0x02u
#define CAP_SAVES    0x04u
#define CAP_CONTROLS 0x08u
#define CAP_DISPLAY  0x10u
#define CAP_AUDIO    0x20u
#define CAP_DIAG     0x40u
#define CAP_RETURN   0x80u
#define CAP_LAUNCH   0x100u
#define CAPS_FRONTEND (CAP_BROWSE | CAP_AUDIO | CAP_DIAG | CAP_RETURN)
/* FABLE FE4 BEGIN switch */
#ifndef GUIREV2_FE4
#define GUIREV2_FE4 0
#endif
/* FABLE FE4 END */

typedef struct {
    const char *name, *sub, *code, *art, *tagline;
    uint32_t    accent;
    int         available;
    uint32_t    caps;
    int         front_w, front_h;        /* placeholder case front @ scale 1 */
    int         thick;                   /* media thickness in world px (side face) */
} consumer_row;

/* One descriptor per consumer drives ONE page implementation (theme, case
 * shape, capabilities). Accents per the REV3.11 brief. */
static consumer_row g_consumers[] = {
    { "GBA",        "Game Boy Advance",       "GBA",  "art_gba",  "HANDHELD CLASSICS  -  32-BIT ON THE GO", 0xFF4AC8FFu, 1, CAPS_FRONTEND, 330, 330, 40 },
/* PRC1 G2 BEGIN SNES row: + the Display / Graphics action (Integer Scaling) */
#if GUIREV2_G2_SNES_GFX
    { "SNES",       "Super Nintendo",         "SNES", "art_snes", "16-BIT LEGENDS",                         0xFFA070FFu, 1, CAPS_FRONTEND | CAP_DISPLAY, 380, 270, 40 },   /* G2: + Integer Scaling */
#else
/* PRC1 G2 END */
    { "SNES",       "Super Nintendo",         "SNES", "art_snes", "16-BIT LEGENDS",                         0xFFA070FFu, 1, CAPS_FRONTEND, 380, 270, 40 },   /* SAVE_SNES_V1: snes_direct ships */
/* PRC1 G2 BEGIN SNES row (end) */
#endif
/* PRC1 G2 END */
/* PS1 FRONTEND BEGIN */
#if GUIREV2_PS1_FRONTEND
/* N64FE BACKEND BEGIN PS1 row: Display / Graphics */
#if GUIREV2_N64_FRONTEND
    { "PS1",        "PlayStation",            "PS1",  "art_ps1",  "THE ORIGINAL 32-BIT PLAYSTATION",        0xFF9AA4C8u, 1, CAPS_FRONTEND | CAP_DISPLAY, 300, 300, 28 },   /* N64 FRONTEND: + the graphics controls */
#else
/* N64FE BACKEND END */
    { "PS1",        "PlayStation",            "PS1",  "art_ps1",  "THE ORIGINAL 32-BIT PLAYSTATION",        0xFF9AA4C8u, 1, CAPS_FRONTEND, 300, 300, 28 },   /* PS1 FRONTEND: psx_direct ships in this bundle */
/* N64FE BACKEND BEGIN PS1 row: Display / Graphics (end) */
#endif
/* N64FE BACKEND END */
#else
/* PS1 FRONTEND END */
    { "PS1",        "PlayStation",            "PS1",  "art_ps1",  "THE ORIGINAL 32-BIT PLAYSTATION",        0xFF9AA4C8u, 0, CAPS_FRONTEND, 300, 300, 28 },
/* PS1 FRONTEND BEGIN */
#endif
/* PS1 FRONTEND END */
/* N64FE BACKEND BEGIN N64 consumer row (index 3) */
#if GUIREV2_N64_FRONTEND
    { FE_N64_NAME, FE_N64_SUB, "N64", FE_N64_ART, FE_N64_TAGLINE, FE_N64_ACCENT, 1, CAPS_FRONTEND | CAP_DISPLAY, FE_N64_FRONT_W, FE_N64_FRONT_H, FE_N64_THICK },   /* n64_direct (R4) ships in this bundle */
#endif
/* N64FE BACKEND END */
    { "PS2",        "PlayStation 2",          "PS2",  "art_ps2",  "DEEP BLUE GENERATION",                   0xFF3C7CFFu, 0, CAPS_FRONTEND, 280, 400, 32 },
    { "Dreamcast",  "Sega Dreamcast",         "DC",   "art_dc",   "128-BIT ARCADE SPIRIT",                  0xFFF2A040u, 0, CAPS_FRONTEND, 300, 300, 28 },
    { "GameCube",   "Nintendo GameCube",      "GC",   "art_gc",   "INDIGO CUBE CLASSICS",                   0xFF7A6CFFu, 0, CAPS_FRONTEND, 280, 400, 32 },
    { "Settings",   "System, theme, audio",   "SYS",  "art_sys",  "SYSTEM",                                 0xFF9099C9u, 1, CAP_AUDIO | CAP_DIAG, 300, 300, 28 },
};
static const int N_CONSUMERS = sizeof(g_consumers)/sizeof(g_consumers[0]);
/* FABLE FE4 BEGIN F-6 planned systems */
#if GUIREV2_FE4
/* The systems LUAp0rt plans but does not ship yet. A marker of its own: `available` is also 0 for a supported system
   whose consumer is simply not in this build, and that case keeps saying NOT INSTALLED. No date, no promise. */
static const char *const g_fe4_planned[] = { "PS2", "DC", "GC" };
static int fe4_planned(const consumer_row *r) {
    if (r->available) return 0;
    for (unsigned i = 0; i < sizeof g_fe4_planned / sizeof g_fe4_planned[0]; i++) {
        const char *a = g_fe4_planned[i], *b = r->code;
        while (*a && *a == *b) { a++; b++; }
        if (!*a && !*b) return 1;
    }
    return 0;
}
#define C_SOON 0xFF9DB2FFu          /* a calm blue-white: "later", not the amber of something missing */
#endif
/* FABLE FE4 END */

/* FRONTEND_ACTIVE UI-03/UI-04: every row says honestly whether it does
 * something on the dashboard (avail 0 -> dimmed, "UNAVAILABLE"). Three
 * DISTINCT destinations: Return to Dashboard (closes the menu, nothing
 * stops), Exit LUAp0rt (clean FE_EXIT back to the host application),
 * Exit to PS5 Home (clean shutdown, then the launch shell calls the host's
 * killApp ONCE -- only offered when the shell reports that killApp exists). */
typedef struct { const char *label; int avail; const char *why; } submenu_row;
static submenu_row g_submenu[] = {
/* FABLE V1 BEGIN F4 words: Browse Games */
#if GUIREV2_FABLE_V1
    { "Browse Games",        1, 0 },
#else
/* FABLE V1 END */
    { "Browse games",        1, 0 },
/* FABLE V1 BEGIN F4 words: Browse Games (end) */
#endif
/* FABLE V1 END */
    { "Recent saves",        0, "UNAVAILABLE" },
    { "Controls",            0, "UNAVAILABLE" },
    { "Display",             0, "UNAVAILABLE" },
    { "Audio",               1, 0 },
    { "Diagnostics",         0, "ON SYSTEM PAGES" },
    { "Return to Dashboard", 1, 0 },
    { "Exit LUAp0rt",        1, 0 },   /* REV3.18 Stage 1: FUNCTIONAL -- normal FE_EXIT cleanup; UI-03 adds the animated shutdown */
    { "Exit to PS5 Home",    1, 0 },   /* UI-03: available only when the shell reports killApp (SHELL_FLAGS bit 2) */
};
static const int N_SUBMENU = sizeof(g_submenu)/sizeof(g_submenu[0]);
#define SUBMENU_BROWSE_ROW       0
#define SUBMENU_AUDIO_ROW        4
#define SUBMENU_RETURN_ROW       6
#define SUBMENU_EXIT_LUAPORT_ROW 7
#define SUBMENU_EXIT_HOME_ROW    8
/* UI-03: the launch shell sets this SHELL_FLAGS bit when its environment
 * provides killApp, and accepts this frontend status as "clean shutdown
 * done, end the host application". Kept local (luaport_launch.h untouched). */
#define LPL_SF_KILLAPP     4u
#define LPL_FE_EXIT_HOME   (-845)
static int g_killapp_ok;           /* the launch shell reported killApp in its environment (SHELL_FLAGS & LPL_SF_KILLAPP) */

/* FABLE V1 BEGIN switch */
#ifndef GUIREV2_FABLE_V1
#define GUIREV2_FABLE_V1 0
#endif
/* FABLE V1 END */
/* ---- REV3.11: consumer page (Image 3) + consumer menu (Image 2) ---------- */
typedef struct { const char *label; uint32_t cap; } page_menu_row;
static const page_menu_row g_page_menu[] = {
    { "Browse Games",         CAP_BROWSE   },
    { "Recent Games",         CAP_RECENT   },
/* FABLE V1 BEGIN F1 system menu: no Save States row */
#if !GUIREV2_FABLE_V1
/* FABLE V1 END */
    { "Saves / Save States",  CAP_SAVES    },
/* FABLE V1 BEGIN F1 system menu: no Save States row (end) */
#endif
/* FABLE V1 END */
    { "Controls",             CAP_CONTROLS },
    { "Display / Graphics",   CAP_DISPLAY  },
    { "Audio",                CAP_AUDIO    },
    { "Diagnostics",          CAP_DIAG     },
    { "Return to Dashboard",  CAP_RETURN   },
};
/* FABLE V1 BEGIN F1 system menu: 7 rows */
#if GUIREV2_FABLE_V1
#define N_PAGE_MENU 7
#define PM_AUDIO_ROW 4
#define PM_DIAG_ROW  5
#define PM_PITCH 66                 /* 7 rows fill the panel the 8 rows filled (8 x 58 = 464, 7 x 66 = 462) */
#else
#define PM_PITCH 58
/* FABLE V1 END */
#define N_PAGE_MENU 8
#define PM_AUDIO_ROW 5
#define PM_DIAG_ROW  6
/* FABLE V1 BEGIN F1 system menu: 7 rows (end) */
#endif
/* FABLE V1 END */
typedef enum { SCR_DASH = 0, SCR_PAGE } screen_t;
typedef enum { PG_FLOW = 0, PG_ACTIONS, PG_MENU } page_region_t;
/* FABLE V1 BEGIN F1 game page: no Resume row */
#if GUIREV2_FABLE_V1
enum { ACT_PLAY = 0, ACT_FAV, ACT_SETTINGS, N_ACTIONS, ACT_RESUME = 99 };   /* Resume is not a row: its case is never reached */
#else
/* FABLE V1 END */
enum { ACT_PLAY = 0, ACT_RESUME, ACT_FAV, ACT_SETTINGS, N_ACTIONS };
/* FABLE V1 BEGIN F1 game page: no Resume row (end) */
#endif
/* FABLE V1 END */
typedef struct { page_region_t region; int action_idx, menu_idx, diag_on; } page_state_t;
enum { TR_NONE = 0, TR_TO_PAGE, TR_TO_DASH };
#define TR_PULSE_MS 180u        /* tile pulse on the dashboard, then the page fades in */
#define TR_IN_MS    460u
#define TR_OUT_MS   260u
#define HERO_IDLE_MS 350u      /* REV3.12o: the hero crossfade (a second background layer) starts only after this much navigation idleness */
#define FLOW_CX     560                   /* selected case: centre-left */
#define FLOW_FLOOR  800
#define FLOW_YC     572                   /* camera height = case centre */
#define FLOW_F      1150                  /* focal length: scale 1.15 at z 1000 */
#define FLOW_G0     285                   /* centre -> first neighbour (px) */
#define FLOW_G1     130                   /* between further neighbours (nine cases on screen; each shows its spine and ~100 px of cover) */
#define FLOW_G0R    285
#define FLOW_G1R    130
#define FLOW_YAW_C  0                     /* the focused case is straight-on; its thickness shows as the off-axis sliver of its right face (flow3d_geom) */
#define FLOW_YAW_L  45                    /* both sides turn toward the selection */
#define FLOW_YAW_R  50                    /* right side a touch more: its spine/depth reads stronger */
#define FLOW_RINGS  4                     /* visible rings each side: 9 cases */
#define FLOW_REFL_SEL 54                  /* REV3.12n: the selection's reflection reaches well into the floor ... */
#define FLOW_REFL_SEL_OLD 36                  /* reflections: a little past the lower third on the selection ... */
#define FLOW_REFL_R1  20
#define FLOW_REFL_R2  12
#define FLOW_REFL_R3  6
/* fixed cool showroom glow (reference): blue-white core over a cyan halo */
#define GLOW_CORE   0xBFE8FFu
#define GLOW_HALO   0x4AC8FFu
#define FLOW_HALO_R 52                    /* halo feather radius (px) around the focused case */
#define GLOW_HALO_DASH 0x7C8CFFu          /* dashboard tile halo: blue-violet of the reference, same blue-white core */
#define DASH_HALO_R 44
#define FLOW_REFL   14                    /* reflection height % (centre + first ring only) */
#define FLOW_CAM_X  960                   /* camera axis (screen column) */
#define FLOW_PERSP  154                   /* 0.6 of the exact off-axis term: coherent vanishing, no edge stretch */
#define PAGE_IX 1340
#define PAGE_IY 236
#define PAGE_IW 532
#define PAGE_IH 760

/* USB provider is read-only; retain legacy /temp0 and /mnt roots until
 * migration is hardware-proven. All consumer roots share one home picker. */
#define ROM_ROOTS(sys) LUAPORT_USB_ROM_ROOT(sys), LUAPORT_LOCAL_ROM_ROOT(sys), "/temp0", \
                       "/mnt/usb0/LUAport/roms/" sys, "/mnt/usb1/LUAport/roms/" sys
static const lib_source_t g_lib_meta[] = {
    { { ROM_ROOTS("gba"), 0 }, ".gba", 0,      "USB + /temp0 ROMs" },
    { { ROM_ROOTS("snes"), 0 }, ".sfc", ".smc", "USB + /temp0 ROMs" },
/* PS1 FRONTEND BEGIN */
#if GUIREV2_PS1_FRONTEND
    { { LUAPORT_USB_ROM_ROOT("psx"), LUAPORT_USB_ROM_ROOT("ps1"), LUAPORT_LOCAL_ROM_ROOT("psx"), "/temp0", 0 }, ".cue", ".pbp", "USB + /temp0 ROMs" },   /* roms/psx first; roms/ps1 is the folder LUAp0rt Setup creates (its system id). One entry per disc: .bin tracks are never listed */
/* N64FE BACKEND BEGIN N64 library source (index 3) */
#if GUIREV2_N64_FRONTEND
    { { LUAPORT_USB_ROM_ROOT("n64"), LUAPORT_LOCAL_ROM_ROOT("n64"), 0 }, ".z64", ".n64", "USB ROMs", ".v64" },   /* all three byte orders; one entry per ROM */
#endif
/* N64FE BACKEND END */
    { { 0 }, 0, 0, 0 }, { { 0 }, 0, 0, 0 },
#else
/* PS1 FRONTEND END */
    { { 0 }, 0, 0, 0 }, { { 0 }, 0, 0, 0 }, { { 0 }, 0, 0, 0 },
/* PS1 FRONTEND BEGIN */
#endif
/* PS1 FRONTEND END */
    { { 0 }, 0, 0, 0 }, { { 0 }, 0, 0, 0 },
};

typedef enum { REG_PICKER = 0, REG_LIBRARY, REG_SUBMENU, REG_FAVS } region_t;   /* UI-08: REG_LIBRARY = the Recent/Library card row, REG_FAVS = Favorites */
typedef struct { region_t region; int consumer_idx, library_idx, submenu_idx; uint32_t t_enter_ms; int fav_idx; } focus_state_t;

/* ----------------------------------------------------------- input ------- */
typedef struct { u32 prev, curr; u64 held_since_us, last_fire_us; } edge_t;
static inline int edge_pressed(edge_t *e, u32 mask) { return (e->curr & mask) && !(e->prev & mask); }
#define NAV_HOLD_DELAY_US   500000ull
#define NAV_HOLD_REPEAT_US  150000ull
static inline int nav_pressed(edge_t *e, u32 mask, u64 now_us) {
    int down = (e->curr & mask) != 0;
    if (!down) return 0;
    if (!(e->prev & mask)) { e->held_since_us = now_us; e->last_fire_us = now_us; return 1; }
    if (now_us - e->held_since_us < NAV_HOLD_DELAY_US) return 0;
    if (now_us - e->last_fire_us  < NAV_HOLD_REPEAT_US) return 0;
    e->last_fire_us = now_us;
    return 1;
}

static u64 g_halo_us;                       /* REV3.12r: halo + orbit draw time this frame (page selection and dashboard tile) */
static u64 g_diag_us; static u32 g_diag_drawn;   /* REV3.13u2: diagnostics overlay draw time this frame / 1 if it was drawn (measurement only) */

/* ---- REV3.14g1: Play -> consumer launch through the shell's launch block (luaport_launch.h) ----
 * g_lpl is 0 when the frontend was started by the single-image launcher: Play then stays unavailable, exactly as before. */
static struct lpl_block *g_lpl;
static int         g_play_enabled;                /* this frame: the Play row is live */
#if GUIREV2_GBA_SAVE_SESSION_LIVE
/* PHASE 3B0 live-observer backing store. Populated from this frontend's
 * single Phase-1 inventory call (line ~2585) and reused BOTH as the
 * after-snapshot (at the LPL_SF_RETURNED observe site) AND as the
 * before-snapshot digest source (at the LPL_ACT_LAUNCH arm site). Kept
 * at file scope so both sites can reach it; populated only when
 * GUIREV2_GBA_SAVE_SESSION_LIVE=1 so disabled builds pay no .bss cost.
 * READ-ONLY copy of a Phase-1 snapshot; never mutated outside the copy. */
static luaport_gba_save_inventory_t g_live_inv;
static int                           g_live_inv_valid;
/* PRC1 G1 BEGIN GBA first save: this entry's inventory found no /savedata0/gba (an empty, known before-state) */
#if GUIREV2_G1_GBA_FIRST_SAVE
static int                           g_live_inv_absent;
#endif
/* PRC1 G1 END */
#if GUIREV2_GBA_SAVE_SESSION_PERSIST
/* Phase 3B1 BSS scratch used for side-file serialization + the universal
 * save_storage readback. Sized to LPSSP_SCRATCH_MIN; each arm reuses it
 * (the side-file is a single rotating record, not an append log). */
static unsigned char                 g_sessobs_scratch[LPSSP_SCRATCH_MIN];
/* Phase 3B1 also runs its OWN pure-RAM selftest once per boot; the
 * banner only prints in the SELFTEST section below, but the result lives
 * here in BSS so a future repeat read is cheap. */
static luaport_save_session_persist_selftest_t g_persist_selftest_result;
#endif
#if GUIREV2_GBA_SAVE_MIRROR_ELIGIBILITY
/* Phase 3C0 BSS scratch for the adapter's Phase-1 revalidation re-run
 * (LUAPORT_SAVE_SCRATCH_MIN is the Phase-1 minimum). The eligibility
 * record itself sits here too so the banner can reach it from the
 * return-path block below. */
static unsigned char                              g_mirror_elig_scratch[LUAPORT_SAVE_SCRATCH_MIN];
static luaport_save_mirror_eligibility_selftest_t g_mirror_elig_selftest_result;
#endif
#if GUIREV2_GBA_SAVE_PAIR_SELFTEST
/* Phase 3C2 selftest scratch -- big enough for serialized manifest +
 * save_storage readback. Result lives in BSS so the banner reaches it. */
static unsigned char                      g_pair_selftest_scratch[LPSPP_SCRATCH_MIN];
static luaport_save_pair_selftest_t       g_pair_selftest_result;
#endif
#if GUIREV2_REAL_MIRROR_WRITER_IMPL
/* Phase 3D1 writer BSS. Source-byte buffers for /savedata0 reads + a
 * scratch buffer the writer hands to save_storage. Sized to the GBA
 * cartridge maximum (128 KiB SRAM + 32 B LGS1 header + 8 KiB scratch).
 * mirror_write_enabled stays 0 in default builds because the compile-
 * time AUTHORITY macro is 0; the writer refuses at step 1 before any
 * of these buffers is touched. */
static unsigned char                      g_mirror_src_sav[131072];
static unsigned char                      g_mirror_src_hdr[64];
/* Phase 3D1 FIX3 (2026-11-17): writer step 12a re-reads the full .sav
 * into `scratch` and only then compares FNV against the committed
 * value. The pre-FIX3 scratch was sized LUAPORT_SAVE_SCRATCH_MIN +
 * LPSPP_MANIFEST_BYTES + 4096 = 8,320 bytes, which gave the step-12a
 * cap (`scratch_bytes - LUAPORT_SAVE_SCRATCH_MIN`) just 4,224 bytes
 * of readback room -- less than any real GBA SRAM save. The R2 HW
 * run on 2026-11-17 reproduced this on a 32,768-byte Metroid Fusion
 * save (writer refused LPSMW_REFUSE_READBACK_SAV at the cap check
 * before luaport_save_read was invoked; the on-USB mirror itself
 * was byte-correct via save_storage's commit-and-.ok-sentinel path).
 *
 * The correct size is LUAPORT_SAVE_SCRATCH_MIN + LUAPORT_SAVE_SIZE_MAX,
 * which accommodates every writer input the step-0 validator in
 * save_pair_mirror_write.c accepts (ctx->sav.size > LUAPORT_SAVE_SIZE_MAX
 * already refuses LPSMW_REFUSE_INPUT). Universal: no cartridge-
 * specific hardcoding; works for any consumer whose save size fits
 * the writer's own architectural cap.
 *
 * .bss-only impact (NOLOAD; no .bin size change):
 *   pre-FIX3:  4096 + 128 + 4096                              =    8,320 B
 *   post-FIX3: 4096 + 1,048,576 + 128 + 4096                  = 1,056,896 B
 *   delta:     exactly LUAPORT_SAVE_SIZE_MAX                  = 1,048,576 B (1 MiB)
 *
 * mirror_write_enabled stays 0 in default builds because the compile-
 * time AUTHORITY macro is 0; the writer refuses at step 1 before any
 * of these buffers is touched. */
static unsigned char                      g_mirror_scratch[LUAPORT_SAVE_SCRATCH_MIN + LUAPORT_SAVE_SIZE_MAX + LPSPP_MANIFEST_BYTES + 4096];

/* FIX3 compile-time contract: the readback cap exposed to writer
 * step 12a (scratch_bytes - LUAPORT_SAVE_SCRATCH_MIN) must be at
 * least LUAPORT_SAVE_SIZE_MAX, i.e., the architectural save-size
 * cap the writer's own input validator enforces. Any future
 * re-sizing that violates this fails at build time, not at HW. */
_Static_assert(
    sizeof(g_mirror_scratch) - LUAPORT_SAVE_SCRATCH_MIN >= LUAPORT_SAVE_SIZE_MAX,
    "g_mirror_scratch: readback cap must accommodate LUAPORT_SAVE_SIZE_MAX "
    "(Phase 3D1 FIX3; grow g_mirror_scratch or shrink the writer's input cap)"
);
#endif
/* U1 MIRROR_CORE BEGIN */
#if GUIREV2_MIRROR_CORE
/* U1: source buffers and scratch for the universal core -- the R3 writer's sizes and its FIX3 read-back
 * contract (any member up to LUAPORT_SAVE_SIZE_MAX fits). .bss only. */
static unsigned char g_mirror_src_sav[131072];
static unsigned char g_mirror_src_hdr[64];
static unsigned char g_mirror_scratch[LUAPORT_SAVE_SCRATCH_MIN + LUAPORT_SAVE_SIZE_MAX + LPSPP_MANIFEST_BYTES + 4096];
_Static_assert(sizeof(g_mirror_scratch) - LUAPORT_SAVE_SCRATCH_MIN >= LUAPORT_SAVE_SIZE_MAX,
               "U1: the core's scratch must hold any member (FIX3 contract)");
static lpmp_policy_t  g_mirror_policy;
static lpmc_result_t  g_mirror_res;
#endif
/* U1 MIRROR_CORE END */
/* S1 MIRROR_SNES BEGIN */
#if GUIREV2_MIRROR_SNES
/* S1: universal observer rows for /savedata0/snes (one row per <8hex>.srm). .bss only. */
static luaport_save_fingerprint_t g_snes_rows[LPSSP_MAX_ENTRIES];
/* S1T1 ARM TIMING BEGIN */
#if GUIREV2_S1_ARM_TIMING
/* S1T1 (diagnostic, S1_ARM_TIMING=1): one inventory's per-phase times as two UDP lines. Printing only. */
static void s1t_print_inv(const char *tag, int status, const lpsna_timing_t *t)
{
    char fl[320]; int o = 0;
    fl[0] = 0;
    printf("SNES ARM TIMING %s: status=%d resolve=%u dir_open=%u walk=%u getdents=%u dir_close=%u reads=%u fnv=%u total=%u"
           " files=%u max_read=%u@%.8s (us)\n", tag, status, t->resolve_us, t->dir_open_us, t->walk_us, t->getdents_calls,
           t->dir_close_us, t->reads_us, t->fnv_us, t->total_us, t->files, t->max_read_us, t->max_read_id);
    for (u32 k = 0; k < t->files && k < LPSNA_TM_FILES && o < (int)sizeof(fl) - 48; k++) {
        snprintf(fl + o, sizeof(fl) - (u32)o, " %.8s:%u:%u:%u", t->id[k], t->bytes[k], t->read_us[k], t->fnv_file_us[k]);
        while (o < (int)sizeof(fl) - 1 && fl[o]) o++;
    }
    printf("SNES ARM TIMING %s FILES (id:bytes:read_us:fnv_us):%s\n", tag, o ? fl : " none");
}
#endif
/* S1T1 ARM TIMING END */
#endif
/* S1 MIRROR_SNES END */
/* S1P1 FE INVENTORY BEGIN */
#if GUIREV2_S1_FE_INVENTORY
#if !GUIREV2_MIRROR_SNES
#error "S1_FE_INVENTORY requires MIRROR_SNES"
#endif
/* S1P1 change 1: the SNES launch-time fingerprints are taken at frontend entry, after any return-side observation, and
 * kept in g_snes_rows; the next SNES Play arms from them without touching /savedata0 in that frame. Valid only for this
 * image (every frontend entry is a fresh copy, so these start at zero). .bss only. */
static lpsna_inventory_t g_snes_fe_inv;
static int               g_snes_fe_valid;
static u64               g_snes_fe_t;
#endif
/* S1P1 FE INVENTORY END */
#if GUIREV2_GBA_SAVE_MIRROR_ROM_FNV_PROBE
/* Phase 3D0.5 FIX1: ROM-FNV probe session state.
 *
 * ROOT CAUSE OF THE FIX1: the initial Phase 3D0.5 implementation stored
 * the probe result in frontend-local .bss. The frontend image is
 * RELOADED from the bundle at every consumer return (same reason
 * Phase 3B0 needed ctx[3] and Phase 3B1 needed a side-file), so the
 * in-memory latch did not survive -- the Check A UDP capture on
 * 2026-11-16 showed `bound=0 arm_nonce_lo=0x00000000 path=''` on the
 * return banner even though the ARM banner recorded a valid probe.
 *
 * FIX1 adds a BOUNDED, FIXED-SIZE, FIXED-PATH side-file at
 *   /luaport_usb/saves/_romfnv/0000000000000000/current.bin
 * written through the universal save_storage reserved-label pipeline
 * (same calls Phase 3B1 uses for `_sessobs`). The in-memory statics
 * below are still used as the fast path for the ARM-site banner and
 * for the three-way comparator; the side-file is the AUTHORITATIVE
 * source of truth across the launch/return boundary.
 *
 * SESSION BINDING: the side-file embeds `bind_digest31 = ctx[3] &
 * 0x7FFFFFFF` at arm time. At return, the observer reads ctx[3]
 * (frontend-owned, survives the reload) and refuses the side-file if
 * the two digests disagree. Phase 3B1 uses the identical binding
 * contract.
 *
 * NO LAUNCH-BLOCK ABI CHANGE: ctx[0..3] + path + title + etc. are
 * untouched. The side-file is a separate reserved namespace that
 * does not collide with /savedata0, /luaport_usb/saves/gba, or
 * /luaport_usb/saves/_sessobs. */
static luaport_rom_fnv_probe_result_t       g_rom_fnv_probe;
static int                                  g_rom_fnv_probe_bound;
static unsigned long long                   g_rom_fnv_probe_arm_nonce;  /* plat_time_us() at arm */
static char                                 g_rom_fnv_probe_path_latch[LPL_PATH_MAX];
/* Chunked-read scratch; sized well above the minimum so a 64 KiB
 * read_chunk_size can fit a single sceKernelRead. */
static unsigned char                        g_rom_fnv_probe_scratch[65536];
/* FIX1 side-file scratch. One buffer reused at arm (serialize + save_write)
 * and at observe (save_read + validate). Sized to LPROM_FNV_PERSIST_SCRATCH_MIN. */
static unsigned char                        g_rom_fnv_probe_persist_scratch[LPROM_FNV_PERSIST_SCRATCH_MIN];
/* FIX1 arm/observe results kept in BSS so both the operator banner and
 * the three-way comparator can reach them. */
static luaport_rom_fnv_probe_persist_arm_t     g_rom_fnv_probe_persist_arm;
static luaport_rom_fnv_probe_persist_observe_t g_rom_fnv_probe_persist_observe;
/* FIX1 probe-source tag reported on the return banner: 0 = not armed
 * this session; 1 = restored from the side-file at return; 2 = in-
 * memory BSS (same-process fast path -- never fires on HW because of
 * the frontend reload, but hosted tests exercise it). */
static int                                  g_rom_fnv_probe_source;
#endif
#endif
static const char *g_play_why;                    /* this frame: the Play row's subtext (0 = none) */
#define LAUNCH_ARM_MS   300u                      /* REV3.15g3a: the longest the pop waits for the selected cover to finish streaming in */
#define LAUNCH_POP_MS   240u                      /* REV3.15g3a: the selected case pops toward the viewer (C3: 180 -> 240, softer) */
#define LAUNCH_FADE_MS  520u                      /* REV3.15g3a: the frozen frame fades into the splash (C3: 350 -> 460; C4R2: 520, a descending reveal with the logo landing) */
static int g_launch_pop_q8 = 256;                 /* scale of the SELECTED case (256 while browsing: no effect) */
static int g_launch_glow_q8;                      /* 0..256 lift of the selected halo toward its full strength (0 while browsing) */
static int g_launch_focus_q8;                     /* C3: 0..256 eased spotlight on the selected case during the pop (0 while browsing) */
static int g_launch_pop_ms;                       /* C4R2: ms since the pop began (drives the light sweep and the footer's quick exit) */
#define smoother_q8 fx_smoother_q8                 /* C4R2: smootherstep (fx_simd.c) -- zero velocity AND acceleration at both ends */
static asset_pcm_t g_confirm_slot;                /* the mixer's Confirm descriptor lives here so the launch sound can go out through the same slot */
static s16 *g_launch_pcm;                         /* the synthesised launch sound (launch_fx.c), 0 if there was no room for it */
static volatile int g_splash_done, g_astop_done;  /* loader-thread jobs: splash plate baked / audio fade finished */
static struct { fb_t fb; lfx_text_t tx; } g_splash_job;
static struct { void *G, *D; u64 us; } g_astop_job;
static void *(*g_loader_entry)(void *);           /* the art loader's real thread function */
static volatile int g_loader_exited = 1;          /* 1 once that function has returned (or no thread was started) */
static u64 g_loader_thr = 0;                      /* G5: the ScePthread handle, kept so the exited thread can be JOINED (stack + object released) */
static void *loader_trampoline(void *arg) { void *r = g_loader_entry(arg); __atomic_store_n(&g_loader_exited, 1, __ATOMIC_RELEASE); return r; }
/* ----------------------------------------------------------- perf -------- */
#define PERF_SAMPLE_FRAMES  60u
typedef struct {
    u32 n; u64 sum_us, min_us, max_us;
    u64 bg_us, anim_us, fog_us, tiles_us, panels_us, copy_us, present_us;
    u64 halo_us; u32 present_stalls, session_present_stalls;   /* REV3.12r: halo cost; frames whose present wait exceeded 20 ms with the CPU under budget */
    u64 diag_us; u32 diag_frames;                              /* REV3.13u2: diagnostics overlay cost and the frames it was drawn on, per window */
    u64 session_t0_us; u32 session_frames;
    u32 over_budget, window_closed, last_over;     /* governor input */
    u32 last_fps_x100, last_cpu_us, last_anim_us, last_fog_us;   /* diagnostics panel */
} perf_t;
static void perf_reset_window(perf_t *p) {
    p->n = 0; p->sum_us = 0; p->min_us = ~0ull; p->max_us = 0;
    p->bg_us = p->anim_us = p->fog_us = p->tiles_us = p->panels_us = p->copy_us = p->present_us = 0;
    p->over_budget = 0; p->window_closed = 0; p->halo_us = 0; p->present_stalls = 0;
    p->diag_us = 0; p->diag_frames = 0;
}
/* CPU side of a frame = everything except the (vsync-blocking) present.
 * Budget: 15.0 ms leaves ~1.6 ms of the 16.67 ms frame for jitter. */
#define ANIM_CPU_BUDGET_US  15000u
static void perf_frame(perf_t *p, u64 frame_us, u64 bg, u64 anim, u64 fog, u64 tiles, u64 panels, u64 copy, u64 present) {
    p->n++; p->session_frames++; p->sum_us += frame_us;
    if (frame_us < p->min_us) p->min_us = frame_us;
    if (frame_us > p->max_us) p->max_us = frame_us;
    p->bg_us += bg; p->anim_us += anim; p->fog_us += fog; p->tiles_us += tiles; p->panels_us += panels; p->copy_us += copy; p->present_us += present;
    p->halo_us += g_halo_us; g_halo_us = 0;                                 /* REV3.12r */
    p->diag_us += g_diag_us; p->diag_frames += g_diag_drawn; g_diag_us = 0; g_diag_drawn = 0;   /* REV3.13u2 */
    if (present > 20000 && frame_us - present <= ANIM_CPU_BUDGET_US) { p->present_stalls++; p->session_present_stalls++; }
    if (frame_us - present > ANIM_CPU_BUDGET_US) p->over_budget++;
    if (p->n < PERF_SAMPLE_FRAMES) return;
    u64 avg = p->sum_us / p->n, fps_x100 = avg ? (100000000ull / avg) : 0;
    printf("PERF: frames=%u avg=%lu us min=%lu max=%lu fps_x100=%lu\n",
           (unsigned)p->n, (unsigned long)avg, (unsigned long)p->min_us, (unsigned long)p->max_us, (unsigned long)fps_x100);
    printf("PERF: sections avg us bg=%lu anim=%lu fog=%lu tiles=%lu panels=%lu copy=%lu present=%lu cpu=%lu over_budget=%u halo=%lu present_stalls=%u diag=%lu diag_frames=%u\n",
           (unsigned long)(p->bg_us / p->n), (unsigned long)(p->anim_us / p->n), (unsigned long)(p->fog_us / p->n), (unsigned long)(p->tiles_us / p->n),
           (unsigned long)(p->panels_us / p->n), (unsigned long)(p->copy_us / p->n), (unsigned long)(p->present_us / p->n),
           (unsigned long)((p->sum_us - p->present_us) / p->n), (unsigned)p->over_budget, (unsigned long)(p->halo_us / p->n), (unsigned)p->present_stalls,
           (unsigned long)(p->diag_us / p->n), (unsigned)p->diag_frames);   /* REV3.13u2: diag = overlay draw time averaged over the window (part of panels); diag_frames = frames it was drawn on */
    { extern void plat_audio_d1_tick(const char *, unsigned); plat_audio_d1_tick("FRONTEND", 10u); }   /* V1_C7 D1: the port deadline, every 10 PERF windows */
    p->last_over = p->over_budget;
    p->last_fps_x100 = (u32)fps_x100; p->last_cpu_us = (u32)((p->sum_us - p->present_us) / p->n);
    p->last_anim_us = (u32)(p->anim_us / p->n); p->last_fog_us = (u32)(p->fog_us / p->n);
    perf_reset_window(p);
    p->window_closed = 1;
}

static void fb_copy(u32 *dst, const u32 *src) {
    u64 *d = (u64 *)dst; const u64 *s = (const u64 *)src;
    u32 n = (u32)((SCR_W * SCR_H) / 2);
    for (u32 i = 0; i < n; i += 4) { d[i] = s[i]; d[i+1] = s[i+1]; d[i+2] = s[i+2]; d[i+3] = s[i+3]; }
}

static int g_usb_file_probe_done;
static int scan_timed(library_t *lib, void *G, void *D, const lib_source_t *src, void *dirbuf, u32 cap) {
    u64 t0 = plat_time_us();
    int n = library_scan_sources(lib, G, D, src, dirbuf, cap);
    /* A single bounded read+seek test on the first discovered USB ROM.
     * Runs only on an explicit shelf scan, never per rendered frame. */
    if (!g_usb_file_probe_done && luaport_storage_usb_root() && src && src->roots[0]) {
        for (int i = 0; i < lib->n_games; ++i) {
            char path[320];
            if (lib->items[i].root == 0 &&
                library_game_path(library_entry(lib, i), path, sizeof(path))) {
                luaport_rom_probe(G, D, path);
                g_usb_file_probe_done = 1;
                break;
            }
        }
    }
    u64 dt = plat_time_us() - t0;
    printf("PERF: library_scan %s -> %d games in %lu us (%s)\n",
           (src && src->label) ? src->label : "(none)", n, (unsigned long)dt, lib->getdents_name);
    for (int r = 0; r < lib->n_roots; r++) {
        if (lib->root_games[r] < 0)
            printf("LIB: root %s -> -1 (rc 0x%08x errno %u)\n", src->roots[r], (unsigned)lib->root_rc[r], (unsigned)lib->root_rc[r] & 0xFFu);
        else
            printf("LIB: root %s -> %d\n", src->roots[r], lib->root_games[r]);
    }
    return n;
}

/* ---- REV3.13u1: per-consumer async scan cache (consumer-agnostic) -------- */
#define LIB_CACHE_MAX     8
#define LIB_CACHE_EMPTY   0
#define LIB_CACHE_PENDING 1
#define LIB_CACHE_READY   2
static library_t    g_lib_cache[LIB_CACHE_MAX];
static volatile int g_lib_state[LIB_CACHE_MAX];
static u8           g_scan_dirbuf[0x2000];
typedef struct { int ci; void *G, *D; } scan_job_t;
static scan_job_t   g_scan_job;

static const char *lib_title_resolver(void *ctx, lib_item_t *it, const char *upper);   /* defined with the art identity */
static void lib_scan_job(void *arg) {
    scan_job_t *j = (scan_job_t *)arg;
    library_set_title_resolver(lib_title_resolver, (void *)(long)j->ci);
    library_scan_sources(&g_lib_cache[j->ci], j->G, j->D,
                         &g_lib_meta[j->ci],
                         g_scan_dirbuf, sizeof(g_scan_dirbuf));
    __atomic_store_n(&g_lib_state[j->ci], LIB_CACHE_READY, __ATOMIC_RELEASE);
}

static void lib_cache_invalidate_all(void) {
    for (int i = 0; i < LIB_CACHE_MAX; i++)
        __atomic_store_n(&g_lib_state[i], LIB_CACHE_EMPTY, __ATOMIC_RELEASE);
}
/* -------------------------------------------------------------------------- */

#if GUIREV2_MOUNT_PROBE
static void probe_cb(const char *name, int is_dir, void *ctx) { (void)ctx; printf("MOUNT:   %s%s\n", name, is_dir ? "/" : ""); }
static void mount_probe(void *G, void *D, void *dirbuf, u32 cap) {
    static const char *const CAND[] = { "/", "/mnt", "/mnt/usb0", "/mnt/usb1", "/mnt/usb2", "/mnt/usb3",
        "/mnt/ext0", "/mnt/ext1", "/usb0", "/usb1", "/mnt/disc", "/mnt/sandbox", "/data", "/user", "/temp0", "/app0", "/dev", 0 };
    for (int i = 0; CAND[i]; i++) {
        s32 rc = library_open_probe(G, D, CAND[i]);
        if (rc >= 0) printf("MOUNT: open %-14s -> OK\n", CAND[i]);
        else         printf("MOUNT: open %-14s -> rc 0x%08x errno %u\n", CAND[i], (unsigned)rc, (unsigned)rc & 0xFFu);
    }
    static const char *const LIST[] = { "/", "/mnt", "/mnt/sandbox", "/data", "/dev", 0 };
    for (int i = 0; LIST[i]; i++) {
        int n = library_list_dir(G, D, LIST[i], dirbuf, cap, 24, probe_cb, 0);
        if (n >= 0) printf("MOUNT: ls %s -> %d entries (cap 24)\n", LIST[i], n);
        else        printf("MOUNT: ls %s -> not openable (rc 0x%08x)\n", LIST[i], (unsigned)n);
    }
}
#endif

/* ============================================================ V1/V2 DRAW == */

#define C_BG_TOP     0xFF060818u
#define C_BG_BOT     0xFF0C1538u
#define C_PANEL      0x9A121C44u
#define C_PANEL_HI   0xC0162250u
#define C_EDGE       0x5A7C8CDCu
#define C_TEXT       0xFFEEF1FFu
#define C_TEXT_SOFT  0xFF9AA3CCu
#define C_TEXT_DIM   0xFF5E6690u
#define C_VIOLET     0xFF9A6BFFu
#define C_BLUE       0xFF4A8CFFu
#define C_GREEN      0xFF4AD3A0u
#define C_AMBER      0xFFF2B45Au
#define C_WHITE      0xFFFFFFFFu

static uint32_t argb_with_alpha(uint32_t c, uint8_t a) { return (c & 0x00FFFFFFu) | ((uint32_t)a << 24); }
static inline uint32_t lerp_rgb_q8(uint32_t a, uint32_t b, int t) {
    int ar = (a >> 16) & 0xFF, ag = (a >> 8) & 0xFF, ab = a & 0xFF, br = (b >> 16) & 0xFF, bg = (b >> 8) & 0xFF, bb = b & 0xFF;
    return ((uint32_t)(ar + (((br - ar) * t) >> 8)) << 16) | ((uint32_t)(ag + (((bg - ag) * t) >> 8)) << 8) | (uint32_t)(ab + (((bb - ab) * t) >> 8));
}
static uint32_t g_sel_glow = 0x4AC8FFu, g_dash_glow = 0x4AC8FFu;   /* eased neon colours (page selection / dashboard focus) */
static uint32_t g_tile_dom[8];              /* dominant colour of each console's artwork (startup; logged, no longer drives the glow) */
static int32_t  g_pulse_q14;                /* sin of the glow pulse clock, -16384..16384 */
static inline uint32_t ease_rgb(uint32_t cur, uint32_t tgt, int a_q8) { return lerp_rgb_q8(cur & 0x00FFFFFFu, tgt & 0x00FFFFFFu, a_q8); }

static inline void blend_px(uint32_t *dst, uint32_t src) {
    uint32_t sa = (src >> 24) & 0xFF;
    if (sa == 0) return;
    if (sa == 0xFF) { *dst = src; return; }
    uint32_t inv = 255 - sa, d = *dst;
    uint32_t r = (((src >> 16) & 0xFF) * sa + ((d >> 16) & 0xFF) * inv) >> 8;
    uint32_t g = (((src >>  8) & 0xFF) * sa + ((d >>  8) & 0xFF) * inv) >> 8;
    uint32_t b = ((src & 0xFF) * sa + (d & 0xFF) * inv) >> 8;
    *dst = 0xFF000000u | (r << 16) | (g << 8) | b;
}
static void draw_disc(fb_t *fb, int cx, int cy, int r, uint32_t argb) {
    if (r <= 0) return;
    int x0 = cx - r - 1, x1 = cx + r + 1, y0 = cy - r - 1, y1 = cy + r + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > fb->w) x1 = fb->w;
    if (y1 > fb->h) y1 = fb->h;
    int32_t r2 = r * r, r2o = (r + 1) * (r + 1);
    uint32_t base_a = argb >> 24;
    for (int py = y0; py < y1; py++) {
        uint32_t *row = fb->pixels + (ptrdiff_t)py * fb->pitch; int32_t dy = py - cy;
        for (int px = x0; px < x1; px++) {
            int32_t dx = px - cx, d2 = dx * dx + dy * dy;
            if (d2 >= r2o) continue;
            uint32_t a = (d2 <= r2) ? 255 : (uint32_t)(((r2o - d2) * 255) / (r2o - r2));
            blend_px(&row[px], argb_with_alpha(argb, (uint8_t)((a * base_a) >> 8)));
        }
    }
}
/* Opaque rounded rectangle with a vertical colour gradient: one store per
 * pixel (no blend), corners bevelled by an integer square root per row. */
static int isqrt_i(int v) { int r = 0, b = 1 << 28; if (v < 0) return 0; while (b > v) b >>= 2; while (b) { int t = r + b; r >>= 1; if (v >= t) { v -= t; r += b; } b >>= 2; } return r; }
/* REV3.12p: exact corner edge in 1/256 px for row offset q inside a radius-r corner (q = r at the tangent row) */
static int rr_edge256(int r, int q) { int v = r * r - q * q; if (v <= 0) return r * 256; return r * 256 - isqrt_i(v * 65536); }
/* FABLE FE4 BEGIN F-7 edge coverage helpers */
#if GUIREV2_FE4
/* The exact edge of a rounded shape on one of its rows, in 1/256 px from the shape's side (0 on a straight row). */
static inline int fe4_edge256(int r, int row, int h) {
    if (row < r) return rr_edge256(r, r - row);
    if (row >= h - r) return rr_edge256(r, row - (h - r - 1));
    return 0;
}
/* Localized anti-aliasing: the one pixel the edge crosses on each side of a corner row, blended by its coverage.
   p = the row, x / w = the shape. Two blends per corner row; the opaque span beside them is untouched. */
static inline void fe4_edge_px(fb_t *fb, uint32_t *p, int x, int w, int e256, uint32_t c) {
    int f = e256 & 255;
    if (!f) return;
    int k = e256 >> 8, lx = x + k, rx = x + w - 1 - k;
    uint32_t ca = argb_with_alpha(c, (uint8_t)(255 - f));
    if (lx >= 0 && lx < fb->w) blend_px(&p[lx], ca);
    if (rx > lx && rx >= 0 && rx < fb->w) blend_px(&p[rx], ca);
}
#endif
/* FABLE FE4 END */
static void fill_round_vgrad(fb_t *fb, int x, int y, int w, int h, int r, uint32_t top, uint32_t bot) {
    if (w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    for (int row = 0; row < h; row++) {
        int py = y + row; if (py < 0 || py >= fb->h) continue;
        uint32_t c = 0xFF000000u | lerp_rgb_q8(top & 0x00FFFFFFu, bot & 0x00FFFFFFu, (row * 256) / h);
        int inset = 0;
        if (row < r) { int q = r - row; inset = r - isqrt_i(r * r - q * q); }
        else if (row >= h - r) { int q = row - (h - r - 1); inset = r - isqrt_i(r * r - q * q); }
        int x0 = x + inset, x1 = x + w - inset;
        if (x0 < 0) x0 = 0;
        if (x1 > fb->w) x1 = fb->w;
        uint32_t *p = fb->pixels + (ptrdiff_t)py * fb->pitch;
        for (int px = x0; px < x1; px++) p[px] = c;
/* FABLE FE4 BEGIN F-7 rounded fill: anti-aliased silhouette */
#if GUIREV2_FE4
        if (inset > 0) fe4_edge_px(fb, p, x, w, fe4_edge256(r, row, h), c);
#endif
/* FABLE FE4 END */
    }
}
/* REV3.12j: the same opaque fill with the tile's glass sheen FOLDED IN: the
 * sheen used to be a blended panel (x+4, y+4, w-8, h/2-4, radius 20) over the
 * fill -- 7 x ~40k blended pixels per frame on the dashboard. Here each row
 * stores two colours (plain / sheened) over the panel's rounded span, so the
 * result is the same picture at the cost of an opaque fill. */
static void fill_round_vgrad_sheen(fb_t *fb, int x, int y, int w, int h, int r, uint32_t top, uint32_t bot, int sheen_a8) {
    if (w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    const int px0 = 4, py0 = 4, pw = w - 8, ph = h / 2 - 4, pr = 20 > pw / 2 ? pw / 2 : 20 > ph / 2 ? ph / 2 : 20;
    for (int row = 0; row < h; row++) {
        int py = y + row; if (py < 0 || py >= fb->h) continue;
        uint32_t c = 0xFF000000u | lerp_rgb_q8(top & 0x00FFFFFFu, bot & 0x00FFFFFFu, (row * 256) / h);
        int inset = 0;
        if (row < r) { int q = r - row; inset = r - isqrt_i(r * r - q * q); }
        else if (row >= h - r) { int q = row - (h - r - 1); inset = r - isqrt_i(r * r - q * q); }
        int x0 = x + inset, x1 = x + w - inset;
        if (x0 < 0) x0 = 0;
        if (x1 > fb->w) x1 = fb->w;
        uint32_t *p = fb->pixels + (ptrdiff_t)py * fb->pitch;
        int prow = row - py0, s0 = x1, s1 = x1;                                   /* sheen span (empty by default) */
        if (sheen_a8 > 0 && prow >= 0 && prow < ph) {
            int pin = 0;
            if (prow < pr) { int q = pr - prow; pin = pr - isqrt_i(pr * pr - q * q); }
            else if (prow >= ph - pr) { int q = prow - (ph - pr - 1); pin = pr - isqrt_i(pr * pr - q * q); }
            s0 = x + px0 + pin; s1 = x + px0 + pw - pin;
            if (s0 < x0) s0 = x0;
            if (s1 > x1) s1 = x1;
            if (s1 < s0) s1 = s0;
        }
        uint32_t cs = 0xFF000000u | lerp_rgb_q8(c & 0x00FFFFFFu, 0xFFFFFFu, sheen_a8);
        for (int px = x0; px < s0; px++) p[px] = c;
        for (int px = s0; px < s1; px++) p[px] = cs;
        for (int px = s1; px < x1; px++) p[px] = c;
/* FABLE FE4 BEGIN F-7 tile face fill: anti-aliased silhouette and sheen edge */
#if GUIREV2_FE4
        if (inset > 0) fe4_edge_px(fb, p, x, w, fe4_edge256(r, row, h), c);
        if (sheen_a8 > 0 && prow >= 0 && prow < ph) fe4_edge_px(fb, p, x + px0, pw, fe4_edge256(pr, prow, ph), cs);
#endif
/* FABLE FE4 END */
    }
}
/* Outline that follows the rounded rectangle (no square corner remnants):
 * per row the same inset as fill_round_vgrad, thickness t inward. */
/* REV3.12p: anti-aliased rounded outline -- the outer and inner corner edges are exact (1/256 px) and the
 * boundary pixels are blended by coverage, so the rim follows a continuous curve instead of integer steps. */
static void round_outline_aa(fb_t *fb, int x, int y, int w, int h, int r, int t, uint32_t c) {
    if (w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    int ri = r - t; uint32_t ca = c >> 24;
    for (int row = 0; row < h; row++) {
        int py = y + row; if (py < 0 || py >= fb->h) continue;
        uint32_t *p = fb->pixels + (ptrdiff_t)py * fb->pitch;
        int corner = row < r || row >= h - r;
        if (!corner) {                                                             /* straight sides */
            for (int k = 0; k < t; k++) { int lx = x + k, rx = x + w - 1 - k; if (lx >= 0 && lx < fb->w) blend_px(&p[lx], c); if (rx >= 0 && rx < fb->w) blend_px(&p[rx], c); }
            continue;
        }
        int q = row < r ? r - row : row - (h - r - 1);                             /* 1..r */
        int eo = rr_edge256(r, q);                                                 /* outer edge from the tile side */
/* FABLE FE4 BEGIN F-7 rounded outline: the inner edge shares the outer edge's centre */
#if !GUIREV2_FE4
/* FABLE FE4 END */
        int qi = q - t, ei = (ri > 0 && qi > 0) ? t * 256 + rr_edge256(ri, qi) : -1;   /* inner edge (-1: this row is solid between the outer edges) */
/* FABLE FE4 BEGIN F-7 rounded outline: the inner edge shares the outer edge's centre (end) */
#else
        /* The inner arc (radius r - t) has the SAME centre as the outer one, so its row offset is q, not q - t. With
           q - t the ring was about half as thick as t around the corners, and the t rows next to the straight sides
           (q <= t) were drawn solid from side to side: a stray line across the whole tile at each corner's tangent row. */
        int ei = ri > 0 ? t * 256 + rr_edge256(ri, q) : -1;                         /* inner edge (-1: this row is solid between the outer edges) */
#endif
/* FABLE FE4 END */
        if (row < t || row >= h - t) ei = -1;
        for (int side = 0; side < 2; side++) {
            int o0 = (eo + 255) >> 8, oc = 255 - (eo & 255);                        /* first fully covered pixel, coverage of the one before */
            int i1 = ei < 0 ? w / 2 : (ei >> 8), ic = ei < 0 ? 0 : (ei & 255);       /* last fully covered pixel + 1, coverage of that pixel */
            for (int k = o0; k < i1 && k < w / 2; k++) { int px = side ? x + w - 1 - k : x + k; if (px >= 0 && px < fb->w) blend_px(&p[px], c); }
            if (eo & 255) { int k = o0 - 1, px = side ? x + w - 1 - k : x + k; if (k >= 0 && px >= 0 && px < fb->w) blend_px(&p[px], argb_with_alpha(c, (uint8_t)(oc * ca / 255))); }
            if (ic && i1 < w / 2) { int px = side ? x + w - 1 - i1 : x + i1; if (px >= 0 && px < fb->w) blend_px(&p[px], argb_with_alpha(c, (uint8_t)(ic * ca / 255))); }
        }
    }
}
static void round_outline(fb_t *fb, int x, int y, int w, int h, int r, int t, uint32_t c) {
    if (w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    for (int row = 0; row < h; row++) {
        int py = y + row; if (py < 0 || py >= fb->h) continue;
        int inset = 0, inset_in = 0;
        if (row < r) { int q = r - row; inset = r - isqrt_i(r * r - q * q); int q2 = (r - t) - (row - t); inset_in = (row < t || r - t <= 0) ? w : (r - t) - isqrt_i((r - t) * (r - t) - (q2 > 0 ? q2 * q2 : 0)); if (q2 <= 0) inset_in = 0; }
        else if (row >= h - r) { int q = row - (h - r - 1); inset = r - isqrt_i(r * r - q * q); int q2 = q - t; inset_in = (row >= h - t || r - t <= 0) ? w : (q2 > 0 ? (r - t) - isqrt_i((r - t) * (r - t) - q2 * q2) : 0); }
        int x0 = x + inset, x1 = x + w - inset;
        uint32_t *p = fb->pixels + (ptrdiff_t)py * fb->pitch;
        if (row < t || row >= h - t || inset_in >= w) {            /* top/bottom band: the whole visible row */
            for (int px = (x0 < 0 ? 0 : x0); px < (x1 > fb->w ? fb->w : x1); px++) blend_px(&p[px], c);
        } else {
            int l0 = x0, l1 = x + inset_in + t, r0 = x + w - inset_in - t, r1 = x1;
            if (l1 > r0) { l1 = r0 = (l0 + r1) / 2; }
            for (int px = (l0 < 0 ? 0 : l0); px < (l1 > fb->w ? fb->w : l1); px++) blend_px(&p[px], c);
            for (int px = (r0 < 0 ? 0 : r0); px < (r1 > fb->w ? fb->w : r1); px++) blend_px(&p[px], c);
        }
    }
}
static void rect_outline(fb_t *fb, int x, int y, int w, int h, int t, uint32_t c) {
    gui_draw_panel(fb, x, y, w, t, 1, c, 0); gui_draw_panel(fb, x, y + h - t, w, t, 1, c, 0);
    gui_draw_panel(fb, x, y + t, t, h - 2 * t, 1, c, 0); gui_draw_panel(fb, x + w - t, y + t, t, h - 2 * t, 1, c, 0);
}
/* One fill panel + four thin edge strips (review T1). */
static void draw_ring_panel(fb_t *fb, int x, int y, int w, int h, int radius, uint32_t fill, uint32_t edge, int ring) {
    gui_draw_panel(fb, x, y, w, h, radius, fill, 0);
    if (ring <= 0) return;
    int r = radius;
    gui_draw_panel(fb, x + r, y,            w - 2 * r, ring, 1, edge, 0);
    gui_draw_panel(fb, x + r, y + h - ring, w - 2 * r, ring, 1, edge, 0);
    gui_draw_panel(fb, x,            y + r, ring, h - 2 * r, 1, edge, 0);
    gui_draw_panel(fb, x + w - ring, y + r, ring, h - 2 * r, 1, edge, 0);
}

/* ---- typography: atlas fonts with bitmap fallback ----------------------- */
enum { TK_TITLE = 0, TK_TILE = 1, TK_UI = 2, TK_SMALL = 3 };
static const asset_font_t *g_font[4];
static const int g_font_fallback_scale[4] = { 4, 3, 2, 1 };
static const int g_font_fallback_track[4] = { 1, 0, 0, 1 };

static int ui_text_w(int kind, const char *s) {
    if (g_font[kind]) return asset_text_w(g_font[kind], s);
    int n = 0; while (s[n]) n++;
    int sc = g_font_fallback_scale[kind], tr = g_font_fallback_track[kind];
    return n ? n * (8 * sc + tr) - tr : 0;
}
static int ui_line_h(int kind) {
    if (g_font[kind]) return (int)g_font[kind]->line_h;
    return 16 * g_font_fallback_scale[kind];
}
/* y = top of the line box. Returns the advance. */
static int ui_text(fb_t *fb, int kind, int x, int y, const char *s, uint32_t color) {
    if (g_font[kind]) return asset_text(fb, g_font[kind], x, y, s, color);
    int sc = g_font_fallback_scale[kind], tr = g_font_fallback_track[kind];
    char one[2] = { 0, 0 }; int pen = x;
    for (const char *p = s; *p; p++) { one[0] = *p; gui_font_draw_clip(fb->pixels, fb->pitch, fb->h, pen, y, one, color, sc); pen += 8 * sc + tr; }   /* review R4: clip to the (possibly clipped) view */
    return pen - x;
}
/* word-wrapped; returns lines drawn */
static int ui_text_wrapped(fb_t *fb, int kind, int x, int y, int maxw, const char *s, uint32_t color, int maxlines) {
    char line[96]; int lines = 0; const char *p = s; int lh = ui_line_h(kind) + 2;
    while (*p && lines < maxlines) {
        int n = 0, cut = 0, lastsp = -1;
        while (p[n] && n < 95) {
            line[n] = p[n]; line[n + 1] = 0;
            if (ui_text_w(kind, line) > maxw) break;
            if (p[n] == ' ') lastsp = n;
            n++;
        }
        cut = n;
        if (p[n] && p[n] != ' ' && lastsp > 0) cut = lastsp;
        if (cut == 0) cut = n ? n : 1;
        line[cut] = 0;
        if (p[cut] && lines == maxlines - 1) {                                  /* last line and text remains: safe truncation */
            int c = cut; if (c > 92) c = 92;
            for (;;) { line[c] = '.'; line[c + 1] = '.'; line[c + 2] = '.'; line[c + 3] = 0; if (c == 0 || ui_text_w(kind, line) <= maxw) break; c--; }
        }
        ui_text(fb, kind, x, y + lines * lh, line, color);
        p += cut; while (*p == ' ') p++;
        lines++;
    }
    return lines;
}
static int fmt_u(char *out, int v) {
    char r[12]; int ri = 0, n = 0;
    if (v <= 0) { out[0] = '0'; return 1; }
    while (v > 0) { r[ri++] = (char)('0' + v % 10); v /= 10; }
    while (ri > 0) out[n++] = r[--ri];
    return n;
}
static void strip_ext(const char *in, char *out, int cap) {
    int n = 0, dot = -1;
    while (in[n] && n < cap - 1) { if (in[n] == '.') dot = n; out[n] = in[n]; n++; }
    out[n] = 0; if (dot > 0) out[dot] = 0;
}

/* ---- background: pack backdrop (upscaled 2x) or procedural bake -------- */
static void bake_background(fb_t *bg, const asset_img_t *plate) {
    if (plate) { asset_blit(bg, plate, 0, 0, bg->w, bg->h, 255); return; }
    uint32_t tr = (C_BG_TOP >> 16) & 0xFF, tg = (C_BG_TOP >> 8) & 0xFF, tb = C_BG_TOP & 0xFF;
    uint32_t br = (C_BG_BOT >> 16) & 0xFF, bgc = (C_BG_BOT >> 8) & 0xFF, bb = C_BG_BOT & 0xFF;
    for (int y = 0; y < bg->h; y++) {
        int t = (y * 256) / bg->h;
        uint32_t c = 0xFF000000u | ((tr + ((br - tr) * t >> 8)) << 16) | ((tg + ((bgc - tg) * t >> 8)) << 8) | (tb + ((bb - tb) * t >> 8));
        uint32_t *row = bg->pixels + (ptrdiff_t)y * bg->pitch;
        for (int x = 0; x < bg->w; x++) row[x] = c;
    }
    gui_draw_glow(bg, 1520, 160, 560, 0x4C6A3CFFu, 0);
    gui_draw_glow(bg,  360, 940, 520, 0x3C3A5CFFu, 0);
    gui_draw_glow(bg, 1180, 1040, 420, 0x30A070FFu, 0);
    for (int k = 0; k < 44; k++) gui_draw_glow(bg, 860 + k * 25, 36 + (k * k * 300) / (43 * 43), 46, 0x58B0A0FFu, 0);
    uint32_t seed = 0x1234567u;
    for (int i = 0; i < 110; i++) {
        seed = seed * 1664525u + 1013904223u; int x = (int)((seed >> 8) % (uint32_t)bg->w);
        seed = seed * 1664525u + 1013904223u; int y = (int)((seed >> 8) % (uint32_t)(bg->h / 2 + 200));
        seed = seed * 1664525u + 1013904223u; int r = (int)((seed >> 12) % 3u);
        draw_disc(bg, x, y, r, (r == 0) ? 0x60FFFFFFu : 0x90E8ECFFu);
    }
}
static void draw_gradient_fallback(fb_t *fb) {
    uint32_t tr = (C_BG_TOP >> 16) & 0xFF, tg = (C_BG_TOP >> 8) & 0xFF, tb = C_BG_TOP & 0xFF;
    uint32_t br = (C_BG_BOT >> 16) & 0xFF, bgc = (C_BG_BOT >> 8) & 0xFF, bb = C_BG_BOT & 0xFF;
    for (int y = 0; y < fb->h; y++) {
        int t = (y * 256) / fb->h;
        uint32_t c = 0xFF000000u | ((tr + ((br - tr) * t >> 8)) << 16) | ((tg + ((bgc - tg) * t >> 8)) << 8) | (tb + ((bb - tb) * t >> 8));
        uint32_t *row = fb->pixels + (ptrdiff_t)y * fb->pitch;
        for (int x = 0; x < fb->w; x++) row[x] = c;
    }
}

/* ---- drawn console glyphs (fallback when the pack is absent) ----------- */
static void glyph_dpad(fb_t *fb, int cx, int cy, int s, uint32_t c) {
    gui_draw_panel(fb, cx - s / 6, cy - s / 2, s / 3, s, 3, c, 0);
    gui_draw_panel(fb, cx - s / 2, cy - s / 6, s, s / 3, 3, c, 0);
}
static void glyph_buttons4(fb_t *fb, int cx, int cy, int d, int r, uint32_t a, uint32_t b, uint32_t c, uint32_t e) {
    draw_disc(fb, cx, cy - d, r, a); draw_disc(fb, cx + d, cy, r, b); draw_disc(fb, cx, cy + d, r, c); draw_disc(fb, cx - d, cy, r, e);
}
static void draw_console_glyph(fb_t *fb, int kind, int cx, int cy, uint32_t accent) {
    const uint32_t body_l = 0xFFD8DCEAu, body_d = 0xFF2A2E40u, screen = 0xFF0A0E22u, shade = 0x30000000u;
    switch (kind) {
    case 0:
        gui_draw_panel(fb, cx - 84, cy - 46, 168, 92, 26, accent, 0); gui_draw_panel(fb, cx - 84, cy + 20, 168, 26, 12, shade, 0);
        gui_draw_panel(fb, cx - 40, cy - 30, 84, 58, 6, screen, 0); gui_draw_panel(fb, cx - 36, cy - 26, 76, 50, 4, 0xFF1C2A5Cu, 0);
        glyph_dpad(fb, cx - 62, cy + 2, 24, body_d); draw_disc(fb, cx + 56, cy - 4, 7, body_d); draw_disc(fb, cx + 70, cy - 14, 7, body_d); break;
    case 1:
        gui_draw_panel(fb, cx - 84, cy - 36, 168, 72, 34, body_l, 0); gui_draw_panel(fb, cx - 84, cy + 6, 168, 30, 16, 0x28000000u, 0);
        glyph_dpad(fb, cx - 46, cy, 28, body_d); glyph_buttons4(fb, cx + 46, cy, 14, 7, 0xFFE8484Cu, 0xFF4A6CF0u, 0xFF4AD3A0u, 0xFFF2C84Au); break;
    case 2: case 3: {
        uint32_t body = (kind == 2) ? body_l : body_d, ink = (kind == 2) ? body_d : 0xFF8A90A8u;
        gui_draw_panel(fb, cx - 80, cy - 34, 160, 56, 24, body, 0); gui_draw_panel(fb, cx - 80, cy - 6, 44, 60, 18, body, 0); gui_draw_panel(fb, cx + 36, cy - 6, 44, 60, 18, body, 0);
        glyph_dpad(fb, cx - 50, cy - 8, 26, ink); glyph_buttons4(fb, cx + 50, cy - 8, 13, 6, 0xFF4AD3A0u, 0xFFE8484Cu, 0xFF4A6CF0u, 0xFFE86BB8u); break; }
    case 4:
        gui_draw_panel(fb, cx - 80, cy - 36, 160, 70, 28, body_l, 0); gui_draw_panel(fb, cx - 26, cy - 50, 52, 28, 8, body_l, 0); gui_draw_panel(fb, cx - 18, cy - 44, 36, 16, 4, 0xFF9AB8C8u, 0);
        glyph_dpad(fb, cx - 46, cy + 2, 26, body_d); glyph_buttons4(fb, cx + 46, cy + 2, 14, 7, 0xFF4AD3A0u, 0xFF4A6CF0u, 0xFFE8484Cu, 0xFFF2C84Au); break;
    case 5:
        gui_draw_panel(fb, cx - 80, cy - 34, 160, 68, 30, 0xFF5A5CE8u, 0); draw_disc(fb, cx - 46, cy - 8, 12, 0xFFB0B4D0u); glyph_dpad(fb, cx - 46, cy + 22, 16, body_d);
        draw_disc(fb, cx + 48, cy - 4, 14, 0xFF4AD3A0u); draw_disc(fb, cx + 30, cy + 8, 7, 0xFFE8484Cu); break;
    default: {
        static const int ox[8] = { 44, 31, 0, -31, -44, -31, 0, 31 }, oy[8] = { 0, 31, 44, 31, 0, -31, -44, -31 };
        for (int i = 0; i < 8; i++) draw_disc(fb, cx + ox[i], cy + oy[i], 11, body_l);
        draw_disc(fb, cx, cy, 40, body_l); draw_disc(fb, cx, cy, 16, 0xFF0A0E22u); break; }
    }
}

/* ---- Image 1: dashboard -------------------------------------------------- */
/* UI-09: the active user's name from sceUserServiceGetUserName (read once at
 * start-up, see user_name_init), "Player" when unavailable. No network, no
 * account access. The old green dot implied an online status nothing here
 * measures, so it is gone. */
static char g_user_label[UI_USER_MAX + 4] = "Player";
static int  g_user_real;
static void draw_header_dashboard(fb_t *fb, int dy) {
    ui_text(fb, TK_TITLE, 48, 24 + dy, "LUAp0rt", C_TEXT);
    int wx = 48 + ui_text_w(TK_TITLE, "LUAp0rt") + 22;
    gui_draw_panel(fb, wx, 40 + dy, 2, 34, 1, C_TEXT_DIM, 0);
    ui_text(fb, TK_UI, wx + 20, 42 + dy, "Universal Emulation Frontend", C_TEXT_SOFT);

    int sfx_off = amix_sfx_mute() || amix_mode() == AMIX_OFF, mus_off = amix_music_mute() || amix_mode() == AMIX_OFF;
    const char *so = sfx_off ? "OFF" : "ON", *mo = mus_off ? "OFF" : "ON";
    int namew = ui_text_w(TK_SMALL, g_user_label);
/* FABLE V1 BEGIN F4 words: the Audio line (its width) */
#if GUIREV2_FABLE_V1
    int total = ui_text_w(TK_SMALL, "Menu Sounds: ") + ui_text_w(TK_SMALL, so) + 36 + ui_text_w(TK_SMALL, "Music: ") + ui_text_w(TK_SMALL, mo) + 36 + 36 + namew;
#else
/* FABLE V1 END */
    int total = ui_text_w(TK_SMALL, "UI Sounds: ") + ui_text_w(TK_SMALL, so) + 36 + ui_text_w(TK_SMALL, "Ambient Music: ") + ui_text_w(TK_SMALL, mo) + 36 + 36 + namew;
/* FABLE V1 BEGIN F4 words: the Audio line (its width) (end) */
#endif
/* FABLE V1 END */
    int x = fb->w - 48 - total, y = 44 + dy;                                      /* right-aligned: long names grow leftwards, never off-screen */
/* FABLE V1 BEGIN F4 words: the Audio line (sounds) */
#if GUIREV2_FABLE_V1
    x += ui_text(fb, TK_SMALL, x, y, "Menu Sounds: ", C_TEXT_SOFT);
#else
/* FABLE V1 END */
    x += ui_text(fb, TK_SMALL, x, y, "UI Sounds: ", C_TEXT_SOFT);
/* FABLE V1 BEGIN F4 words: the Audio line (sounds) (end) */
#endif
/* FABLE V1 END */
    x += ui_text(fb, TK_SMALL, x, y, so, sfx_off ? C_TEXT_DIM : C_BLUE) + 18;
    gui_draw_panel(fb, x, y - 2, 2, 28, 1, C_TEXT_DIM, 0); x += 18;
/* FABLE V1 BEGIN F4 words: the Audio line (music) */
#if GUIREV2_FABLE_V1
    x += ui_text(fb, TK_SMALL, x, y, "Music: ", C_TEXT_SOFT);
#else
/* FABLE V1 END */
    x += ui_text(fb, TK_SMALL, x, y, "Ambient Music: ", C_TEXT_SOFT);
/* FABLE V1 BEGIN F4 words: the Audio line (music) (end) */
#endif
/* FABLE V1 END */
    x += ui_text(fb, TK_SMALL, x, y, mo, mus_off ? C_TEXT_DIM : C_BLUE) + 18;
    gui_draw_panel(fb, x, y - 2, 2, 28, 1, C_TEXT_DIM, 0); x += 18;
    draw_disc(fb, x + 14, y + 12, 14, 0xFF2A3C7Cu); draw_disc(fb, x + 14, y + 7, 5, C_TEXT_SOFT); draw_disc(fb, x + 14, y + 18, 7, C_TEXT_SOFT);
    ui_text(fb, TK_SMALL, x + 36, y, g_user_label, g_user_real ? C_TEXT : C_TEXT_SOFT);
}
static void draw_section_label(fb_t *fb, int x, int y, const char *title, const char *sub, uint32_t accent) {
    gui_draw_panel(fb, x, y + 4, 4, 40, 2, accent, 0);
    ui_text(fb, TK_TILE, x + 24, y, title, C_TEXT);
    if (sub) ui_text(fb, TK_SMALL, x + 24, y + 48, sub, C_TEXT_SOFT);
}

/* REV3.12k: the tile FACE (glass surface) is a baked picture: gradient fill with the folded sheen, a
 * top-left showroom light, the system accent pooling inside the glass at the floor, a 1-px inner edge light
 * and a two-radius contact shadow under the art. Baked once per tile and state into direct memory
 * (`tile_faces_init`); the focused tile's face is nearest-neighbour scaled per frame inside its rounded
 * outline (opaque stores), so the richer look costs the same as the REV3.12j flat fill. When direct memory
 * is short the face falls back to the flat folded-sheen fill. */
static u32 *g_tile_face[2][8]; static int g_tile_face_ok, g_tile_baking;
static void tile_face_paint(fb_t *fb, int x, int y, int w, int h, uint32_t ac, int focused) {
    fill_round_vgrad_sheen(fb, x, y, w, h, 24, focused ? lerp_rgb_q8(0x1E2A5Cu, ac, 128) : lerp_rgb_q8(0x1A2452u, ac, 64), focused ? 0x0E1434u : 0x0A1030u, focused ? 0x16 : 0x0C);
    gui_draw_glow(fb, x + 62, y + 34, 150, argb_with_alpha(C_WHITE, (uint8_t)(focused ? 0x30 : 0x22)), 0);        /* showroom key light, top-left */
    gui_draw_glow(fb, x + w / 2, y + h - 26, 132, argb_with_alpha(ac, (uint8_t)(focused ? 0x5C : 0x40)), 0);     /* the accent pooling inside the glass at the floor */
    gui_draw_glow(fb, x + w - 36, y + h - 48, 120, argb_with_alpha(ac, (uint8_t)(focused ? 0x34 : 0x24)), 0);   /* REV3.12m: secondary rim light, bottom-right, in the accent */
    for (int k = 0; k < 4; k++) {                                                                               /* REV3.12m: vignette -- the corners fall away (depth) */
        int cx = (k & 1) ? x + w - 10 : x + 10, cy = (k & 2) ? y + h - 10 : y + 10;
        gui_draw_glow(fb, cx, cy, 96, 0x48000000u, 0);
    }
    gui_draw_glow(fb, x + w / 2, y + 14 + 165 - 16, 86, 0x90000000u, 0);                                      /* contact shadow under the art: wide ... */
    gui_draw_glow(fb, x + w / 2, y + 14 + 165 - 10, 46, 0x78000000u, 0);                                      /* ... and tight */
    gui_draw_glow(fb, x + w / 2, y + 14 + 165 + 4, 70, argb_with_alpha(ac, 0x30), 0);                          /* REV3.12m: the art's own light pooling just under it (separates art from floor) */
    gui_draw_panel(fb, x + 26, y + 2, w - 52, 1, 1, argb_with_alpha(C_WHITE, (uint8_t)(focused ? 0x90 : 0x6C)), 0);   /* REV3.12m: bright glass rim along the top edge */
    gui_draw_panel(fb, x + 26, y + 3, w - 52, 1, 1, argb_with_alpha(C_WHITE, (uint8_t)(focused ? 0x34 : 0x24)), 0);
    round_outline_aa(fb, x, y, w, h, 24, 1, focused ? 0x60FFFFFFu : 0x48FFFFFFu);                            /* inner edge light (REV3.12p: anti-aliased, baked) */
}
static void blit_face_scaled(fb_t *fb, int sx, int sy, int sw, int sh, const u32 *face, int fw, int fh) {
    int r = 24; u32 dfx = (u32)((fw << 16) / (sw > 0 ? sw : 1));
    for (int row = 0; row < sh; row++) {
        int py = sy + row; if (py < 0 || py >= fb->h) continue;
        int e256 = 0;                                                               /* corner edge, 1/256 px from the tile's side */
        if (row < r) { int q = r - row; e256 = rr_edge256(r, q); }
        else if (row >= sh - r) { int q = row - (sh - r - 1); e256 = rr_edge256(r, q); }
        int inset = (e256 + 255) >> 8, cov = 255 - ((e256 & 255) ? (e256 & 255) : 255);   /* coverage of the pixel just outside the full span */
        int x0 = inset, x1 = sw - inset;
        if (sx + x0 < 0) x0 = -sx;
        if (sx + x1 > fb->w) x1 = fb->w - sx;
        const u32 *sp = face + (ptrdiff_t)(row * fh / sh) * fw; uint32_t *dp = fb->pixels + (ptrdiff_t)py * fb->pitch + sx;
        u32 fx = (u32)x0 * dfx;
/* FABLE FE4 BEGIN F-7 focused tile: the scaled face stays inside its own shape */
#if !GUIREV2_FE4
/* FABLE FE4 END */
        for (int px = x0; px < x1; px++, fx += dfx) dp[px] = sp[fx >> 16];
/* FABLE FE4 BEGIN F-7 focused tile: the scaled face stays inside its own shape (end) */
#else
        /* The enlarged face is sampled from a baked face whose own corners are cut to the same radius; near the corner
           the samples fell outside that shape and showed its cleared texels as dark specks along the rim. On corner
           rows the sample column is kept inside the face's rounded span. */
        int fe4_lo = (fe4_edge256(r, row * fh / sh, fh) + 255) >> 8, fe4_hi = fw - 1 - fe4_lo;
        if (fe4_lo > 0) for (int px = x0; px < x1; px++, fx += dfx) { int s = (int)(fx >> 16); dp[px] = sp[s < fe4_lo ? fe4_lo : s > fe4_hi ? fe4_hi : s]; }
        else for (int px = x0; px < x1; px++, fx += dfx) dp[px] = sp[fx >> 16];
#endif
/* FABLE FE4 END */
        if (e256 && (e256 & 255) && inset > 0) {                                     /* REV3.12p: anti-aliased silhouette -- one blended pixel per side per corner row */
            int lx = inset - 1, rx = sw - inset;
/* FABLE FE4 BEGIN F-7 focused tile: left edge pixel from inside the face */
#if !GUIREV2_FE4
/* FABLE FE4 END */
            if (sx + lx >= 0 && sx + lx < fb->w) blend_px(&dp[lx], argb_with_alpha(sp[((u32)lx * dfx) >> 16], (uint8_t)cov));
/* FABLE FE4 BEGIN F-7 focused tile: left edge pixel from inside the face (end) */
#else
            if (sx + lx >= 0 && sx + lx < fb->w) { int s = (int)(((u32)lx * dfx) >> 16); blend_px(&dp[lx], argb_with_alpha(sp[s < fe4_lo ? fe4_lo : s], (uint8_t)cov)); }
#endif
/* FABLE FE4 END */
/* FABLE FE4 BEGIN F-7 focused tile: right edge pixel from inside the face */
#if !GUIREV2_FE4
/* FABLE FE4 END */
            if (sx + rx >= 0 && sx + rx < fb->w) blend_px(&dp[rx], argb_with_alpha(sp[((u32)rx * dfx) >> 16], (uint8_t)cov));
/* FABLE FE4 BEGIN F-7 focused tile: right edge pixel from inside the face (end) */
#else
            if (sx + rx >= 0 && sx + rx < fb->w) { int s = (int)(((u32)rx * dfx) >> 16); blend_px(&dp[rx], argb_with_alpha(sp[s > fe4_hi ? fe4_hi : s], (uint8_t)cov)); }
#endif
/* FABLE FE4 END */
        }
    }
}
static void draw_consumer_tile(fb_t *fb, int x, int y, int w, int h, int kind, const consumer_row *r,
                               const asset_img_t *art, int focused, int32_t scale_q8)
{
    int sx = x, sy = y, sw = w, sh = h;
    if (focused && scale_q8 > 0) {
        int dw = (w * (scale_q8 - 256)) >> 8, dh = (h * (scale_q8 - 256)) >> 8;
        sw = w + dw; sh = h + dh; sx = x - dw / 2; sy = y - dh / 2 - 10;
    }
    uint32_t ac = r->accent & 0x00FFFFFFu;
    if (focused) {
        int pulse = 200 + ((g_pulse_q14 + 16384) * 56 >> 15);                                          /* 200..256: calmer on the dashboard */
        gui_draw_glow(fb, sx + sw / 2, sy + sh + 14, 130, argb_with_alpha(GLOW_HALO_DASH, (uint8_t)((0x8C * pulse) >> 8)), 0);   /* light pooling on the floor */
        { u64 th0 = plat_time_us(); flow3d_halo_fine(1); flow3d_halo_rrect(fb, sx, sy, sw, sh, 24, DASH_HALO_R, GLOW_CORE, GLOW_HALO_DASH, (uint32_t)pulse); flow3d_halo_fine(0); g_halo_us += plat_time_us() - th0; }   /* REV3.12r: timed */   /* REV3.12i: bold, round-cornered, additive halo; REV3.12p: per-pixel inner band at the corners */
    }
    if (g_tile_baking) tile_face_paint(fb, sx, sy, sw, sh, ac, focused);                                /* baking: paint the full face */
    else if (g_tile_face_ok && kind < 8) blit_face_scaled(fb, sx, sy, sw, sh, g_tile_face[focused ? 1 : 0][kind], w, h);
    else fill_round_vgrad_sheen(fb, sx, sy, sw, sh, 24, focused ? lerp_rgb_q8(0x1C2656u, ac, 120) : lerp_rgb_q8(0x18224Eu, ac, 56), focused ? 0x0E1434u : 0x0B112Cu, focused ? 0x16 : 0x0A);
    if (focused) {
        int pulse = 200 + ((g_pulse_q14 + 16384) * 56 >> 15);
        round_outline_aa(fb, sx, sy, sw, sh, 24, 2, argb_with_alpha(GLOW_CORE, (uint8_t)((0xC0 * pulse) >> 8)));               /* thin blue-white rim inside the halo (REV3.12p: anti-aliased) */
    }
    if (art && !g_tile_face_ok && !g_tile_baking) gui_draw_glow(fb, sx + sw / 2, sy + 14 + (int)art->h - 10, 60, 0x70000000u, 0);   /* fallback only: the baked face carries the shadow */
    if (art) {
        int aw = (int)art->w, ah = (int)art->h;
        if (focused && scale_q8 > 256) { aw = (aw * scale_q8) >> 8; ah = (ah * scale_q8) >> 8; }
        if (aw == (int)art->w && ah == (int)art->h) asset_blit(fb, art, sx + (sw - aw) / 2, sy + 14 + (focused ? 0 : 2), aw, ah, 255);
        else asset_blit_nn(fb, art, sx + (sw - aw) / 2, sy + 14, aw, ah, 255);
    } else {
/* N64FE UI BEGIN fallback tile glyph: index 3 is N64 */
#if GUIREV2_N64_FRONTEND
        draw_console_glyph(fb, kind == 3 ? 2 : kind > 3 ? kind - 1 : kind, sx + sw / 2, sy + sh / 2 - 34, r->accent);
#else
/* N64FE UI END */
        draw_console_glyph(fb, kind, sx + sw / 2, sy + sh / 2 - 34, r->accent);
/* N64FE UI BEGIN fallback tile glyph: index 3 is N64 (end) */
#endif
/* N64FE UI END */
    }
    int nk = TK_TILE;
    int nw = ui_text_w(nk, r->name);
    ui_text(fb, nk, sx + (sw - nw) / 2, sy + sh - 118, r->name, C_TEXT);
    int subw = ui_text_w(TK_SMALL, r->sub);
    ui_text(fb, TK_SMALL, sx + (sw - subw) / 2, sy + sh - 72, r->sub, C_TEXT_SOFT);
    const char *st = r->available ? "READY" : "NOT INSTALLED";
    uint32_t pc = r->available ? C_GREEN : C_AMBER;
/* FABLE FE4 BEGIN F-6 tile label: COMING SOON */
#if GUIREV2_FE4
    if (fe4_planned(r)) { st = "COMING SOON"; pc = C_SOON; }
#endif
/* FABLE FE4 END */
    int pw = ui_text_w(TK_SMALL, st) + 22;
    gui_draw_panel(fb, sx + (sw - pw) / 2, sy + sh - 36, pw, 26, 13, argb_with_alpha(pc, 0x30), 0);
    ui_text(fb, TK_SMALL, sx + (sw - pw) / 2 + 11, sy + sh - 35, st, pc);
}

/* REV3.12j: unfocused tiles never change (fill, sheen, edge, art shadow, art, texts are all static),
 * so each is baked ONCE into direct memory and drawn as opaque row copies inside its rounded
 * outline; only the focused tile is drawn live (halo, pooling, scaled art). Falls back to the live
 * path when direct memory is short. */
static u32 *g_tile_plate[8]; static int g_tile_plate_ok, g_tile_pw, g_tile_ph, g_tile_plate_n;   /* REV3.12r3: g_tile_plate_n = plates actually allocated */
static void tile_plates_init(int tw, int th, const asset_img_t *const *art, int n) {
    g_tile_pw = tw; g_tile_ph = th; g_tile_plate_ok = n > 0; g_tile_face_ok = n > 0;
    for (int st = 0; st < 2 && g_tile_face_ok; st++) for (int i = 0; i < n && i < 8; i++) {   /* faces: unfocused + focused */
        g_tile_face[st][i] = (u32 *)dmem_alloc((u64)tw * th * 4);
        if (!g_tile_face[st][i]) { g_tile_face_ok = 0; break; }
        for (int k = 0; k < tw * th; k++) g_tile_face[st][i][k] = 0;
        fb_t ffb; ffb.pixels = g_tile_face[st][i]; ffb.pitch = tw; ffb.w = tw; ffb.h = th;
        tile_face_paint(&ffb, 0, 0, tw, th, g_consumers[i].accent & 0x00FFFFFFu, st);
    }
    for (int i = 0; i < n && i < 8; i++) {                                                  /* full unfocused tiles (face + art + text) */
        g_tile_plate[i] = (u32 *)dmem_alloc((u64)tw * th * 4);
        if (!g_tile_plate[i]) { g_tile_plate_ok = 0; break; }
        g_tile_plate_n++;
        for (int k = 0; k < tw * th; k++) g_tile_plate[i][k] = 0;
        fb_t pfb; pfb.pixels = g_tile_plate[i]; pfb.pitch = tw; pfb.w = tw; pfb.h = th;
        g_tile_baking = !g_tile_face_ok;                                                     /* no faces: paint the face live into the plate */
        draw_consumer_tile(&pfb, 0, 0, tw, th, i, &g_consumers[i], art[i], 0, 0);
        g_tile_baking = 0;
    }
    printf("PERF: dashboard tile faces %s, plates %s %d/%d (%d x %d KB direct memory each; faces carry key light, accent pooling, contact shadow; unfocused tiles are opaque row copies)\n",
           g_tile_face_ok ? "baked (x2 states)" : "unavailable -> flat fill", g_tile_plate_ok ? "baked" : "unavailable -> live tiles", g_tile_plate_n, n, n, tw * th * 4 / 1024);
}
static void blit_tile_plate(fb_t *fb, int x, int y, int i) {
    const u32 *pl = g_tile_plate[i]; int w = g_tile_pw, h = g_tile_ph, r = 24;
    for (int row = 0; row < h; row++) {
        int py = y + row; if (py < 0 || py >= fb->h) continue;
        int inset = 0;
        if (row < r) { int q = r - row; inset = r - isqrt_i(r * r - q * q); }
        else if (row >= h - r) { int q = row - (h - r - 1); inset = r - isqrt_i(r * r - q * q); }
        int x0 = inset, x1 = w - inset;
        if (x + x0 < 0) x0 = -x;
        if (x + x1 > fb->w) x1 = fb->w - x;
        uint32_t *dp = fb->pixels + (ptrdiff_t)py * fb->pitch + x; const u32 *sp = pl + (ptrdiff_t)row * w;
        for (int px = x0; px < x1; px++) dp[px] = sp[px];
/* FABLE FE4 BEGIN F-7 unfocused tile: anti-aliased silhouette */
#if GUIREV2_FE4
        if (inset > 0) {                                  /* the colour is the plate's own first inside pixel */
            int e = fe4_edge256(r, row, h), f = e & 255;
            if (f) {
                int k = e >> 8, rx = w - 1 - k;
                if (x + k >= 0 && x + k < fb->w) blend_px(&dp[k], argb_with_alpha(sp[k + 1], (uint8_t)(255 - f)));
                if (rx > k && x + rx >= 0 && x + rx < fb->w) blend_px(&dp[rx], argb_with_alpha(sp[rx - 1], (uint8_t)(255 - f)));
            }
        }
#endif
/* FABLE FE4 END */
    }
}

/* UI-04: the submenu is a bounded, controller-scrolled list. Rows are drawn
 * into a clipped view of the panel interior (every primitive clips to the
 * view), the first visible row follows the selection with a one-row margin
 * (ui_scroll_first) and the pixel offset eases toward it (ui_scroll_ease),
 * so nothing ever reaches the footer. Controller hints live in the footer. */
#define SUBMENU_PITCH 52
static int g_sub_first, g_sub_scroll_px;
/* FABLE V1 BEGIN F4 words: the volume summary in whole words */
#if GUIREV2_FABLE_V1
static char *fv1_vol_part(char *o, const char *name, int mute, int vol) {
    while (*name) *o++ = *name++;
    if (mute) { *o++ = 'o'; *o++ = 'f'; *o++ = 'f'; }
    else { o += fmt_u(o, vol * 100 / 256); *o++ = '%'; }
    return o;
}
static void fv1_vol_text(char *v) {                        /* at most "Music 100%  Sounds 100%": 23 characters and the end mark */
    v = fv1_vol_part(v, "Music ", amix_music_mute(), amix_music_vol());
    *fv1_vol_part(v, "  Sounds ", amix_sfx_mute(), amix_sfx_vol()) = 0;
}
#endif
/* FABLE V1 END */
static int submenu_avail(int i, const char **why) {
    if (i == SUBMENU_EXIT_HOME_ROW && !g_killapp_ok) { if (why) *why = "UNAVAILABLE"; return 0; }
    if (why) *why = g_submenu[i].why;
    return g_submenu[i].avail;
}
/* FABLE V1 BEGIN M1 menus: step to the next row that is shown */
#if GUIREV2_FABLE_V1
static int fv1_pm_step(uint32_t caps, int i, int d) {      /* system menu: Browse Games (first) and Return (last) are always shown */
    do i += d; while (i > 0 && i < N_PAGE_MENU - 1 && !(caps & g_page_menu[i].cap));
    return i;
}
static int fv1_sub_step(int i, int d) {                    /* dashboard settings list: i itself when no shown row lies that way */
    for (int j = i + d; j >= 0 && j < N_SUBMENU; j += d) if (submenu_avail(j, 0)) return j;
    return i;
}
#endif
/* FABLE V1 END */
static void draw_submenu(fb_t *fb, int x, int y, int w, int h, const focus_state_t *fs)
{
    draw_ring_panel(fb, x, y, w, h, 20, C_PANEL, C_EDGE, 1);
    ui_text(fb, TK_SMALL, x + 24, y + 20, "MENU", C_TEXT_DIM);
    int active = (fs->region == REG_SUBMENU);
    const int top = y + 54, bottom = y + h - 14;
    if (top < 0 || bottom > fb->h || bottom <= top) return;
    int vis = (bottom - top) / SUBMENU_PITCH;
/* FABLE V1 BEGIN M1 dashboard settings: scroll by shown rows */
#if GUIREV2_FABLE_V1
    int fv1_n = 0, fv1_sel = 0, fv1_row = 0;
    for (int i = 0; i < N_SUBMENU; i++) if (submenu_avail(i, 0)) { if (i == fs->submenu_idx) fv1_sel = fv1_n; fv1_n++; }
    g_sub_first = ui_scroll_first(fv1_sel, fv1_n, vis, g_sub_first);
#else
/* FABLE V1 END */
    g_sub_first = ui_scroll_first(fs->submenu_idx, N_SUBMENU, vis, g_sub_first);
/* FABLE V1 BEGIN M1 dashboard settings: scroll by shown rows (end) */
#endif
/* FABLE V1 END */
    g_sub_scroll_px = ui_scroll_ease(g_sub_scroll_px, g_sub_first * SUBMENU_PITCH);
    fb_t v = { .pixels = fb->pixels + (ptrdiff_t)top * fb->pitch, .w = fb->w, .h = bottom - top, .pitch = fb->pitch };
    for (int i = 0; i < N_SUBMENU; i++) {
        int ry = 10 + i * SUBMENU_PITCH - g_sub_scroll_px;
/* FABLE V1 BEGIN M1 dashboard settings: only the rows that act */
#if GUIREV2_FABLE_V1
        if (!submenu_avail(i, 0)) continue;
        ry = 10 + fv1_row++ * SUBMENU_PITCH - g_sub_scroll_px;
#endif
/* FABLE V1 END */
        if (ry + SUBMENU_PITCH < 0 || ry - 12 > v.h) continue;
        int selected = active && fs->submenu_idx == i;
        const char *why = 0; int avail = submenu_avail(i, &why);
        if (selected) {
            gui_draw_glow(&v, x + w / 2, ry + 16, 90, argb_with_alpha(C_VIOLET, 0x50), 0);
            draw_ring_panel(&v, x + 12, ry - 8, w - 24, 46, 12, argb_with_alpha(C_VIOLET, 0x48), argb_with_alpha(C_VIOLET, 0xC0), 1);
            gui_draw_panel(&v, x + 12, ry - 2, 4, 34, 2, C_VIOLET, 0);
            if (avail) ui_text(&v, TK_UI, x + w - 40, ry, ">", C_TEXT);   /* C3: only rows that act get the chevron, so a status badge never moves */
/* FABLE V1 BEGIN M1 dashboard settings: no line under the last shown row */
#if GUIREV2_FABLE_V1
        } else if (fv1_row < fv1_n) {
#else
/* FABLE V1 END */
        } else if (i < N_SUBMENU - 1) {
/* FABLE V1 BEGIN M1 dashboard settings: no line under the last shown row (end) */
#endif
/* FABLE V1 END */
            gui_draw_panel(&v, x + 24, ry + 42, w - 48, 1, 1, 0x30506AB0u, 0);
        }
        ui_text(&v, TK_UI, x + 30, ry, g_submenu[i].label, selected ? C_WHITE : avail ? C_TEXT : C_TEXT_DIM);
        if (i == SUBMENU_AUDIO_ROW && amix_mode() != AMIX_OFF) {
            char vv[24]; int n = 0;
/* FABLE V1 BEGIN F4 words: the volume summary (dashboard list) */
#if GUIREV2_FABLE_V1
            fv1_vol_text(vv); (void)n;
#else
/* FABLE V1 END */
            vv[n++] = 'M'; vv[n++] = ' '; n += fmt_u(vv + n, amix_music_mute() ? 0 : amix_music_vol() * 100 / 256); vv[n++] = '%';
/* FABLE V1 BEGIN F4 words: the volume summary (dashboard list) (end) */
#endif
/* FABLE V1 END */
/* FABLE V1 BEGIN F4 words: the volume summary (dashboard list, second half) */
#if GUIREV2_FABLE_V1
            ;
#else
/* FABLE V1 END */
            vv[n++] = ' '; vv[n++] = ' '; vv[n++] = 'S'; vv[n++] = ' '; n += fmt_u(vv + n, amix_sfx_mute() ? 0 : amix_sfx_vol() * 100 / 256); vv[n++] = '%'; vv[n] = 0;
/* FABLE V1 BEGIN F4 words: the volume summary (dashboard list, second half) (end) */
#endif
/* FABLE V1 END */
            int vw = ui_text_w(TK_SMALL, vv);
            ui_text(&v, TK_SMALL, x + w - 30 - vw - (selected ? 24 : 0), ry + 6, vv, selected ? C_TEXT : C_TEXT_DIM);
        } else if (!avail && why) {
            /* C3: the status is a right-aligned pill badge in its own column. The label's measured end is checked
               against it; if a label ever reached the badge, a compact lock glyph replaces the text (never overlap). */
            int lab_end = x + 30 + ui_text_w(TK_UI, g_submenu[i].label) + 16;
            int bw = ui_text_w(TK_SMALL, why) + 22, bx = x + w - 26 - bw;
            uint32_t edge = selected ? 0xA0B4BEE6u : 0x5C8A94B8u, ink = selected ? C_TEXT_SOFT : C_TEXT_DIM;
            if (bx >= lab_end) {
                draw_ring_panel(&v, bx, ry + 3, bw, 28, 14, 0x24101830u, edge, 1);
                ui_text(&v, TK_SMALL, bx + 11, ry + 5, why, ink);
            } else {
                int lx = x + w - 26 - 22;
                rect_outline(&v, lx + 5, ry + 4, 12, 13, 2, edge);                 /* shackle */
                gui_draw_panel(&v, lx + 1, ry + 13, 20, 16, 3, edge, 0);            /* body */
            }
        }
    }
    /* scroll cues: soft fades + chevrons when rows continue above / below */
    if (g_sub_scroll_px > 0) { gui_draw_panel(fb, x + 12, top, w - 24, 10, 4, 0x60101838u, 0); ui_text(fb, TK_SMALL, x + w / 2 - 6, top - 22, "^", C_TEXT_SOFT); }
/* FABLE V1 BEGIN M1 dashboard settings: the 'more below' cue counts shown rows */
#if GUIREV2_FABLE_V1
    if (fv1_n > vis && g_sub_scroll_px < (fv1_n - vis) * SUBMENU_PITCH) { gui_draw_panel(fb, x + 12, bottom - 10, w - 24, 10, 4, 0x60101838u, 0); ui_text(fb, TK_SMALL, x + w / 2 - 6, bottom - 12, "v", C_TEXT_SOFT); }
#else
/* FABLE V1 END */
    if (N_SUBMENU > vis && g_sub_scroll_px < (N_SUBMENU - vis) * SUBMENU_PITCH) { gui_draw_panel(fb, x + 12, bottom - 10, w - 24, 10, 4, 0x60101838u, 0); ui_text(fb, TK_SMALL, x + w / 2 - 6, bottom - 12, "v", C_TEXT_SOFT); }
/* FABLE V1 BEGIN M1 dashboard settings: the 'more below' cue counts shown rows (end) */
#endif
/* FABLE V1 END */
}

/* ---- UI-01 / UI-02 / UI-03: confirmation modal, notices, exit sequence ------
   REV3.18 Stage 1 bugs fixed here (operator video, 2026-11-18):
     UI-01  while the modal was open the input block ended in `continue`, which
            skipped the WHOLE render + present for every frame the modal was up:
            the frame showing "Cancel" highlighted stayed on screen, so moving
            right changed the selection without ever drawing it. The modal now
            consumes input and the frame still renders and presents.
     UI-02  the "not enabled" notice was dismissed by `btn.curr != 0` -- the X
            that opened it was still held on the next frame, so it vanished at
            once (flicker) and the action looked like it needed repeating. All
            modal/notice decisions are edge-based now (ui_logic.c), an accepted
            exit is latched, and a second exit request is refused while one runs.
   Destinations (never merged): EXK_LUAPORT returns to the host application
   through the hardware-proven FE_EXIT path; EXK_HOME runs the same clean
   shutdown and then returns LPL_FE_EXIT_HOME so the launch shell -- still
   running after this image has released everything -- calls killApp ONCE. */
enum { EXK_HOME = 0, EXK_LUAPORT = 1 };
static ui_modal_t g_modal;
static ui_exit_t  g_exit;
static int        g_exit_luaport_requested = 0;   /* the exit sequence reached DONE: the loop breaks at its top */
static int        g_exit_final_kind = -1;          /* EXK_* of the completed sequence */
static struct { int on; uint32_t t0; char title[80]; char body[160]; char body2[160]; } g_notice;
static void str_copy(char *d, int cap, const char *s) { int n = 0; if (s) while (s[n] && n < cap - 1) { d[n] = s[n]; n++; } d[n] = 0; }
static void notice_show(uint32_t t_ms, const char *title, const char *body, const char *body2) {
    g_notice.on = 1; g_notice.t0 = t_ms;
    str_copy(g_notice.title, sizeof g_notice.title, title);
    str_copy(g_notice.body, sizeof g_notice.body, body);
    str_copy(g_notice.body2, sizeof g_notice.body2, body2);
}
static inline uint32_t al(uint32_t c, int pa);
static int32_t ease_out_q8(int32_t p);
/* multiply every pixel by keep/256 (0 = black) */
static void dim_frame(fb_t *fb, int keep_q8) {
    if (keep_q8 >= 256) return;
    if (keep_q8 < 0) keep_q8 = 0;
    for (int yy = 0; yy < fb->h; yy++) {
        u32 *row = fb->pixels + (ptrdiff_t)yy * fb->pitch;
        for (int xx = 0; xx < fb->w; xx++) {
            u32 p = row[xx];
            u32 rb = ((p & 0x00FF00FFu) * (u32)keep_q8 >> 8) & 0x00FF00FFu, g = ((p & 0x0000FF00u) * (u32)keep_q8 >> 8) & 0x0000FF00u;
            row[xx] = 0xFF000000u | rb | g;
        }
    }
}
/* C4 launch transition state. The spotlight is no longer a separate full-screen pass: the pop frame is drawn
   undimmed into the shadow buffer and the spotlight is applied by the shadow->framebuffer copy that happens
   anyway (fx_copy_cols, SSE2). The fade then reuses the LAST spotlight as per-column weights of the frozen
   frame, so the picture is continuous: one SSE2 pass per fade frame (fx_mix_cols). */
static u16 g_spot_w1[SCR_W];   /* C4R1: one weight per column */
static int g_spot_on, g_spot_half, g_spot_depth;
static fx_light_t g_spot_light;   /* C4R2: the descending light sweep of the pop (0 rows lit outside the band) */
static u32 *g_fx_row;             /* C4R2: one cached scratch row (direct memory) where the splash overlays are composed -- the framebuffer is never read */
/* S1P1 LOADBAR BEGIN */
#if !GUIREV2_LOADBAR
/* S1P1 LOADBAR END */
static lfx_beam_t g_beam;         /* C4R3: this fade frame's loading beam (head + trail) */
/* S1P1 LOADBAR BEGIN */
#endif
/* S1P1 LOADBAR END */
#define BEAM_C0 0xFF00E5FFu       /* the tracer's start colour (cyan) -- also the record's trc_color_start */
#define BEAM_C1 0xFFC300FFu       /* its end colour (violet) */
/* C4R3: when the consumer's own tracer starts moving. On hardware (C4R2, five launches) the consumer's first
   hold frame comes 1.868-1.872 s after the hand-off; until then nothing presents and the screen keeps the
   frontend's last frame (the beam at rest on the curve's start). Starting the consumer's clock there makes its
   unchanged ping-pong begin from that same point at zero speed -- no jump, a smooth turn. If it ever runs
   earlier, its dot simply waits at the start (elapsed is clamped at 0); later, it has eased only a little. */
#define BEAM_RESUME_US   1870000u
#define BEAM_CYCLE_US    2400000u /* consumer ping-pong: 1.2 s each way (was 1.8 s) -- an even glide in its short window */
#define SPOT_RAMP        72       /* spotlight edge ramp (px) */
#define SPOT_DEPTH      185       /* C4R2: was 150 -- deeper sides, the cover stands out more */
#define SWEEP_GAIN      150       /* C4R2: peak extra light on the open span, Q8 (+59 %) */
#define SWEEP_TAIL      260       /* rows of trailing light above the head */
#define SWEEP_LEAD       48       /* rows of soft fall below the head */
#define REVEAL_FEATHER  300       /* C4R2: the splash arrives top-down through a 300-row soft edge ... */
#define REVEAL_GLOW_H   170       /* ... led by a band of light ... */
#define REVEAL_GLOW     150       /* ... of up to +59 % */
/* C4R2 fade frame: the splash plate is revealed top-down (fx_reveal_row) while the frozen page -- still under
   its spotlight -- dips out, row by row in one SSE2 pass. The wordmark "lands" (a glow that settles from 1.14x
   onto the plate's letters, then a shine across them) and the three loading dots pulse in turn once the reveal
   has passed them. Those rows are composed in a cached scratch row; every overlay is 0 at p = 256, so the
   last frame is the plate exactly and the hand-off is unchanged. */
static void launch_fade_frame(u32 *dst, const u32 *page, const u32 *plate, int p) {
    int x0, x1;
    fx_cols_spot(g_spot_w1, SCR_W, FLOW_CX, g_spot_half, SPOT_RAMP, g_spot_depth, 256, &x0, &x1);
/* S1P1 LOADBAR BEGIN */
#if GUIREV2_LOADBAR
    lfx_arrival_frame(dst, page, plate, SCR_W, SCR_H, g_spot_w1, p, g_fx_row, REVEAL_FEATHER, REVEAL_GLOW_H, REVEAL_GLOW, 0);   /* no beam: the bar is in the plate */
#else
/* S1P1 LOADBAR END */
    lfx_arrival_frame(dst, page, plate, SCR_W, SCR_H, g_spot_w1, p, g_fx_row, REVEAL_FEATHER, REVEAL_GLOW_H, REVEAL_GLOW, &g_beam);
/* S1P1 LOADBAR BEGIN */
#endif
/* S1P1 LOADBAR END */
}
/* C4 launch timing: one summary line per phase at hand-off, nothing per frame */
typedef struct { u32 frames, over, missed, worst_us, cpu_worst_us, first_cpu_us, t0_ms, t1_ms; u64 sum_us, cpu_sum_us; } lperf_t;
static lperf_t g_lperf[5];
static u64     g_last_present_abs;
static void lperf_frame(int phase, u64 present_abs, u64 cpu_us, uint32_t t_ms) {
    u64 iv = g_last_present_abs ? present_abs - g_last_present_abs : 0;
    g_last_present_abs = present_abs;
    if (phase < 1 || phase > 4) return;
    lperf_t *q = &g_lperf[phase];
    if (!q->frames) { q->t0_ms = t_ms; q->first_cpu_us = (u32)cpu_us; }
    q->t1_ms = t_ms; q->frames++;
    q->sum_us += iv; if (iv > q->worst_us) q->worst_us = (u32)iv;
    if (iv > 16667u + 500u) q->over++;                      /* 0.5 ms tolerance for vsync jitter (idle frames measure 16.62-16.70 ms) */
    if (iv > 25000u) q->missed++;                           /* a whole vsync was missed */
    q->cpu_sum_us += cpu_us; if (cpu_us > q->cpu_worst_us) q->cpu_worst_us = (u32)cpu_us;
}
static void lperf_report(uint32_t t_total_ms) {
    static const char *nm[5] = { "", "arm", "pop", "fade", "splash" };
    u32 fr = 0, ov = 0, mi = 0, worst = 0;
    for (int i = 1; i <= 4; i++) {
        lperf_t *q = &g_lperf[i]; if (!q->frames) continue;
        fr += q->frames; ov += q->over; mi += q->missed; if (q->worst_us > worst) worst = q->worst_us;
        printf("LAUNCH PERF: %-6s frames=%u span=%u ms | frame interval avg=%u us worst=%u us over_16.7ms=%u missed_vsync=%u | cpu avg=%u us worst=%u us first=%u us\n",
               nm[i], (unsigned)q->frames, (unsigned)(q->t1_ms - q->t0_ms), (unsigned)(q->sum_us / q->frames), (unsigned)q->worst_us,
               (unsigned)q->over, (unsigned)q->missed, (unsigned)(q->cpu_sum_us / q->frames), (unsigned)q->cpu_worst_us, (unsigned)q->first_cpu_us);
    }
    printf("LAUNCH PERF: total  frames=%u press->hand-off %u ms | worst interval %u us, %u over 16.7 ms, %u missed vsync (the arm phase's first frame carries the Play press's launch-request work)\n",
           (unsigned)fr, (unsigned)t_total_ms, (unsigned)worst, (unsigned)ov, (unsigned)mi);
}
/* one button, identical focus treatment for every button of every modal */
static void draw_modal_button(fb_t *fb, int x, int y, int w, int h, const char *label, int selected, int pressed, int a) {
    if (selected) {
        gui_draw_glow(fb, x + w / 2, y + h / 2, 118, al(argb_with_alpha(C_VIOLET, pressed ? 0x80 : 0x58), a), 0);
        draw_ring_panel(fb, x, y, w, h, 14, al(argb_with_alpha(C_VIOLET, pressed ? 0x78 : 0x52), a), al(argb_with_alpha(C_VIOLET, 0xD8), a), 1);
        round_outline_aa(fb, x, y, w, h, 14, 2, al(argb_with_alpha(GLOW_CORE, 0xC8), a));
    } else {
        draw_ring_panel(fb, x, y, w, h, 14, al(0x60152038u, a), al(0x6043587Cu, a), 1);
    }
    int lw = ui_text_w(TK_UI, label);
    ui_text(fb, TK_UI, x + (w - lw) / 2, y + h / 2 - 12, label, al(selected ? C_WHITE : C_TEXT_SOFT, a));
}
static void draw_modal(fb_t *fb, uint32_t t_ms) {
    if (!g_modal.open) return;
    uint32_t age = t_ms - g_modal.opened_ms;
    int a = age >= 160 ? 256 : (int)(age * 256u / 160u); a = ease_out_q8(a);
    dim_frame(fb, 256 - ((148 * a) >> 8));
    const int W = fb->w, H = fb->h, pw = 780, ph = 330;
    const int px = (W - pw) / 2, py = (H - ph) / 2 + ((256 - a) * 18 >> 8);
    draw_ring_panel(fb, px, py, pw, ph, 20, al(0xE6121A40u, a), al(C_EDGE, a), 1);
    gui_draw_glow(fb, px + pw - 70, py + 50, 120, al(argb_with_alpha(C_VIOLET, 0x30), a), 0);
    if (g_modal.kind == EXK_LUAPORT) {
        ui_text(fb, TK_TITLE, px + 40, py + 34,  "Exit LUAp0rt?", al(C_WHITE, a));
/* FABLE V1 BEGIN F4 words: the Exit question */
#if GUIREV2_FABLE_V1
        ui_text(fb, TK_UI,    px + 40, py + 108, "LUAp0rt closes and you go back to your PS5 game.", al(C_TEXT, a));
#else
/* FABLE V1 END */
        ui_text(fb, TK_UI,    px + 40, py + 108, "LUAp0rt closes and returns to the host application.", al(C_TEXT, a));
/* FABLE V1 BEGIN F4 words: the Exit question (end) */
#endif
/* FABLE V1 END */
        ui_text(fb, TK_UI,    px + 40, py + 146, "Favorites are saved; audio and memory are released first.", al(C_TEXT_DIM, a));
    } else {
        ui_text(fb, TK_TITLE, px + 40, py + 34,  "Exit to PS5 Home?", al(C_WHITE, a));
        ui_text(fb, TK_UI,    px + 40, py + 108, "LUAp0rt shuts down cleanly, then the host application closes.", al(C_TEXT, a));
        ui_text(fb, TK_UI,    px + 40, py + 146, "Save in your game first.", al(C_TEXT_DIM, a));
    }
    const int bw = 270, bh = 70, gap = 36, by = py + ph - bh - 34, cx = px + pw / 2;
    draw_modal_button(fb, cx - bw - gap / 2, by, bw, bh, "Cancel", g_modal.sel == UIM_SEL_CANCEL, 0, a);
    draw_modal_button(fb, cx + gap / 2, by, bw, bh, "Exit", g_modal.sel == UIM_SEL_CONFIRM, g_modal.latched, a);
}
static void draw_notice(fb_t *fb, uint32_t t_ms) {
    if (!g_notice.on) return;
    uint32_t age = t_ms - g_notice.t0;
    int a = age >= 160 ? 256 : (int)(age * 256u / 160u); a = ease_out_q8(a);
    const int pw = 940, ph = g_notice.body2[0] ? 168 : 132, px = (fb->w - pw) / 2, py = 112 + ((256 - a) * 14 >> 8);
    draw_ring_panel(fb, px, py, pw, ph, 18, al(0xEE121A40u, a), al(C_EDGE, a), 1);
    gui_draw_panel(fb, px + 24, py + 28, 4, ph - 56, 2, al(C_AMBER, a), 0);
    ui_text(fb, TK_UI, px + 48, py + 24, g_notice.title, al(C_WHITE, a));
    ui_text(fb, TK_SMALL, px + 48, py + 70, g_notice.body, al(C_TEXT_SOFT, a));
    if (g_notice.body2[0]) ui_text(fb, TK_SMALL, px + 48, py + 104, g_notice.body2, al(C_TEXT_DIM, a));
}

/* ---- UI-10: DualSense button glyphs + the context footer -------------------- */
#define GLYPH_INK   0xFFDCE2FFu          /* one line colour for every glyph */
#define GLYPH_FILL  0xF0101630u          /* one inner fill for every glyph */
/* anti-aliased filled rounded shape with a radius per corner (tl, tr, br, bl) */
static void fill_shape4(fb_t *fb, int x, int y, int w, int h, int rtl, int rtr, int rbr, int rbl, uint32_t c) {
    if (w <= 0 || h <= 0) return;
    uint32_t ca = c >> 24;
    for (int row = 0; row < h; row++) {
        int py = y + row; if (py < 0 || py >= fb->h) continue;
        int eL = 0, eR = 0;
        if (row < rtl) eL = rr_edge256(rtl, rtl - row); else if (row >= h - rbl) eL = rr_edge256(rbl, row - (h - rbl - 1));
        if (row < rtr) eR = rr_edge256(rtr, rtr - row); else if (row >= h - rbr) eR = rr_edge256(rbr, row - (h - rbr - 1));
        int x0 = (eL + 255) >> 8, x1 = w - ((eR + 255) >> 8);
        uint32_t *p = fb->pixels + (ptrdiff_t)py * fb->pitch;
        for (int k = x0; k < x1; k++) { int px = x + k; if (px >= 0 && px < fb->w) blend_px(&p[px], c); }
        if ((eL & 255) && x0 > 0) { int px = x + x0 - 1; if (px >= 0 && px < fb->w) blend_px(&p[px], argb_with_alpha(c, (uint8_t)((255 - (eL & 255)) * ca / 255))); }
        if ((eR & 255) && x1 < w) { int px = x + x1; if (px >= 0 && px < fb->w) blend_px(&p[px], argb_with_alpha(c, (uint8_t)((255 - (eR & 255)) * ca / 255))); }
    }
}
static void outline_shape4(fb_t *fb, int x, int y, int w, int h, int r0, int r1, int r2, int r3, uint32_t ink, uint32_t fill) {
    fill_shape4(fb, x, y, w, h, r0, r1, r2, r3, ink);
    fill_shape4(fb, x + 2, y + 2, w - 4, h - 4, r0 > 2 ? r0 - 2 : 0, r1 > 2 ? r1 - 2 : 0, r2 > 2 ? r2 - 2 : 0, r3 > 2 ? r3 - 2 : 0, fill);
}
static void glyph_line(fb_t *fb, int x0, int y0, int x1, int y1, uint32_t c) {
    int adx = x1 > x0 ? x1 - x0 : x0 - x1, ady = y1 > y0 ? y1 - y0 : y0 - y1, n = adx > ady ? adx : ady;
    if (n == 0) { draw_disc(fb, x0, y0, 1, c); return; }
    for (int i = 0; i <= n; i++) draw_disc(fb, x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n, 1, c);
}
/* returns the glyph width; (x, cy) = left edge, vertical centre */
static int draw_btn_glyph(fb_t *fb, int btn, int x, int cy, int a) {
    uint32_t ink = al(GLYPH_INK, a), fill = al(GLYPH_FILL, a);
    switch (btn) {
    case UIB_CROSS: case UIB_CIRCLE: case UIB_SQUARE: case UIB_TRIANGLE: {
        int r = 13, cx = x + r;
        draw_disc(fb, cx, cy, r, ink); draw_disc(fb, cx, cy, r - 2, fill);
        if (btn == UIB_CROSS) { glyph_line(fb, cx - 4, cy - 4, cx + 4, cy + 4, ink); glyph_line(fb, cx - 4, cy + 4, cx + 4, cy - 4, ink); }
        else if (btn == UIB_CIRCLE) { draw_disc(fb, cx, cy, 5, ink); draw_disc(fb, cx, cy, 3, fill); }
        else if (btn == UIB_SQUARE) rect_outline(fb, cx - 5, cy - 5, 10, 10, 2, ink);
        else { glyph_line(fb, cx, cy - 6, cx - 6, cy + 4, ink); glyph_line(fb, cx - 6, cy + 4, cx + 6, cy + 4, ink); glyph_line(fb, cx + 6, cy + 4, cx, cy - 6, ink); }
        return 2 * r;
    }
    case UIB_L1: case UIB_R1: {                       /* shoulder bumper: wide, low, outer-top corner swept */
        int w = 44, h = 24, left = btn == UIB_L1;
        outline_shape4(fb, x, cy - h / 2, w, h, left ? 11 : 5, left ? 5 : 11, 4, 4, ink, fill);
        const char *t = left ? "L1" : "R1"; int tw = ui_text_w(TK_SMALL, t);
        ui_text(fb, TK_SMALL, x + (w - tw) / 2, cy - ui_line_h(TK_SMALL) / 2 - 1, t, ink);
        return w;
    }
    case UIB_L2: case UIB_R2: {                       /* trigger: taller, rounded crown, squarer foot */
        int w = 38, h = 30, left = btn == UIB_L2;
        outline_shape4(fb, x, cy - h / 2, w, h, left ? 14 : 9, left ? 9 : 14, 3, 3, ink, fill);
        const char *t = left ? "L2" : "R2"; int tw = ui_text_w(TK_SMALL, t);
        ui_text(fb, TK_SMALL, x + (w - tw) / 2, cy - ui_line_h(TK_SMALL) / 2 + 1, t, ink);
        return w;
    }
    default: {                                        /* d-pad: the arms that act are lit */
        int cx = x + 13, hi_h = btn != UIB_DPAD_V, hi_v = btn != UIB_DPAD_H;
        uint32_t on = ink, off = al(0x60DCE2FFu, a);
        gui_draw_panel(fb, cx - 4, cy - 13, 9, 10, 2, hi_v ? on : off, 0);
        gui_draw_panel(fb, cx - 4, cy + 4, 9, 10, 2, hi_v ? on : off, 0);
        gui_draw_panel(fb, cx - 13, cy - 4, 10, 9, 2, hi_h ? on : off, 0);
        gui_draw_panel(fb, cx + 4, cy - 4, 10, 9, 2, hi_h ? on : off, 0);
        gui_draw_panel(fb, cx - 3, cy - 3, 7, 7, 1, off, 0);
        return 27;
    }
    }
}
/* C3: the footer is a dedicated control bar -- a 14 px feather, then a near-opaque deep-blue band with a lit
   hairline. Content scrolled under it is pushed back to ~30 % so the hints never sit on art; the hints are
   centred in the band with brighter labels and wider spacing. vis (0..256) fades the whole bar (launch). */
#define FOOTER_H       76
#define FOOTER_FEATHER 14
static uint32_t g_hint_sig, g_hint_t0;
static void draw_footer(fb_t *fb, int ctx, uint32_t flags, uint32_t t_ms, int vis) {
    if (vis <= 0) return;
    if (vis > 256) vis = 256;
    int y0 = fb->h - FOOTER_H;
    for (int r = 0; r < FOOTER_H; r++) {
        int keep = r < FOOTER_FEATHER ? 256 - r * (256 - 78) / FOOTER_FEATHER : 78;
        keep = 256 - (((256 - keep) * vis) >> 8);
        int tint = (keep <= 200 && r >= FOOTER_FEATHER / 2) ? 1 : 0;
        u32 *row = fb->pixels + (ptrdiff_t)(y0 + r) * fb->pitch;
        for (int xx = 0; xx < fb->w; xx++) {
            u32 p = row[xx];
            u32 rb = ((p & 0x00FF00FFu) * (u32)keep >> 8) & 0x00FF00FFu, g = ((p & 0x0000FF00u) * (u32)keep >> 8) & 0x0000FF00u;
            row[xx] = 0xFF000000u | (tint ? rb + 0x00060014u : rb) | (tint ? g + 0x00000600u : g);   /* deep-blue band; cannot overflow at keep <= 200 */
        }
    }
    gui_draw_panel(fb, 48, y0 + FOOTER_FEATHER, fb->w - 96, 1, 1, al(0x58A8B4FFu, vis), 0);   /* lit hairline at the band's top */
    ui_hint_t h[8]; int n = ui_footer_hints(ctx, flags, h, 8);
    uint32_t sig = ui_hints_sig(h, n);
    if (sig != g_hint_sig) { g_hint_sig = sig; g_hint_t0 = t_ms; }
    uint32_t age = t_ms - g_hint_t0; int a = age >= 180 ? 256 : (int)(age * 256u / 180u);
    a = (a * vis) >> 8;
    int cy = y0 + FOOTER_FEATHER + (FOOTER_H - FOOTER_FEATHER) / 2, x = 72, slide = (256 - a) * 10 >> 8;
    for (int i = 0; i < n; i++) {
        x += draw_btn_glyph(fb, h[i].btn, x + slide, cy, a);
        if (h[i].btn2 >= 0) { x += 6; x += draw_btn_glyph(fb, h[i].btn2, x + slide, cy, a); }
        x += 12;
        x += ui_text(fb, TK_SMALL, x + slide, cy - ui_line_h(TK_SMALL) / 2, h[i].label, al(0xFFF0F3FFu, a));
        x += 48;
        if (x > fb->w - 72) break;                                         /* safe area */
    }
}

/* ---- per-game art identity (REV3.11c; images stream from art_cache) ---- */
typedef struct { u64 key; const artc_meta_t *cat; } game_art_t;
/* UI-06: no per-library arrays any more (REV3.21 kept g_gart[512] and
 * g_fav[8][512]). The art identity lives in each library item, set once by
 * the scan's title resolver; GA()/GE() hand out per-frame views. */
static game_art_t g_ga_line[64];
static const game_art_t *GA(const library_t *lib, int i) {
    static const game_art_t none = { 0, 0 };
    if (!lib || !lib->items || i < 0 || i >= lib->n_games) return &none;
    game_art_t *a = &g_ga_line[i & 63]; a->key = lib->items[i].art_key; a->cat = (const artc_meta_t *)lib->items[i].cat;
    return a;
}
static const game_entry_t *GE(const library_t *lib, int i) { return library_entry(lib, i); }
/* UX1 RESUME BEGIN */
#if GUIREV2_RESUME_ANY
/* UX1: game i's file name in a library's string area, for ui_resume_index (no copy, no entry-cache traffic) */
static const char *resume_name_cb(void *ctx, int i, int *len) {
    const library_t *lib = (const library_t *)ctx;   /* called only for a library with games (items and strs are set) */
    *len = (int)lib->items[i].fn_len; return lib->strs + lib->items[i].fn_off;
}
#endif
/* UX1 RESUME END */
static int g_art_hits;
static u64 g_fog_us;
static u32 g_frame;                         /* current frame id, for the art cache */
static int g_cur_sys;                       /* consumer whose library is in g_lib */
/* scan-thread title resolver (library.c calls it once per indexed file): the
 * REV3.21 art key, the catalog record, and the display title used for the
 * alphabetical order and sections (UI-05) */
static const char *lib_title_resolver(void *ctx, lib_item_t *it, const char *upper) {
    int sys = (int)(long)ctx;
    it->art_key = assets_art_key(upper);
    artc_resolve(sys, it->art_key);             /* C6: USB game index -> resident table (this is the boot / loader thread, never the render loop) */
    const artc_meta_t *m = artc_meta(sys, it->art_key);
    it->cat = m;
    return (m && m->display[0]) ? m->display : 0;
}
/* after each scan: statistics + artbot beacons (no image loads here) */
#define ART_NEED_BEACON_MAX 512                 /* log volume cap only -- the library itself has no game cap */
static void resolve_art(const library_t *lib, int sys) {
    g_art_hits = 0; g_cur_sys = sys;
    int ids = 0;
    for (int i = 0; i < lib->n_games; i++) {
        if (artc_has(sys, lib->items[i].art_key, ARTC_BX)) g_art_hits++;
        if (lib->items[i].cat) ids++;
    }
    if (lib->n_games > 0) printf("ART: sys %d: %d/%d games have box art, catalog ids for %d\n", sys, g_art_hits, lib->n_games, ids);
    /* REV3.19 artbot: one structured beacon per game whose box art is missing
       from the current cache (tools/artbot.py). UI-06: at most
       ART_NEED_BEACON_MAX lines per scan so a very large library cannot flood
       the UDP log; the SUMMARY line keeps its REV3.19 format and a separate
       CAP line says how many beacons were held back. */
    static u8 beacons_done[8];
    if (lib->n_games > 0 && sys >= 0 && sys < 8 && !beacons_done[sys]) {
        beacons_done[sys] = 1;                                                  /* UI-06: once per system per frontend entry (REV3.21 re-emitted on every picker move) */
        int need = 0, emitted = 0;
        for (int i = 0; i < lib->n_games; i++) {
            if (artc_has(sys, lib->items[i].art_key, ARTC_BX)) continue;
            need++;
            if (emitted >= ART_NEED_BEACON_MAX) continue;
            const game_entry_t *g = GE(lib, i);
            printf("ART NEED: sys=%d key=%016llx name=\"%s\" file=\"%s\" has_catalog=%d\n",
                   sys, (unsigned long long)lib->items[i].art_key, g->name, g->filename, lib->items[i].cat ? 1 : 0);
            emitted++;
        }
        printf("ART NEED SUMMARY: sys=%d scanned=%d missing_bx=%d catalog_ids=%d\n", sys, lib->n_games, need, ids);
        if (need > emitted) printf("ART NEED CAP: sys=%d beacons_emitted=%d held_back=%d (log volume cap; the library is complete)\n", sys, emitted, need - emitted);
    }
}
/* resident image or NULL; *alpha = fade-in Q8 (0..256) since it became resident */
static const asset_img_t *art_image(int sys, const game_art_t *a, int kind, int *alpha) {
    u32 rf = 0; const asset_img_t *im = artc_get(sys, a->key, kind, g_frame, &rf);
    int fa = im ? (int)((g_frame - rf + 1) * 24) : 0; if (fa > 256) fa = 256;
    if (alpha) *alpha = fa;
    return im;
}
static void game_title(const game_entry_t *g, const game_art_t *a, char *out, int cap) {
    if (a && a->cat && a->cat->display[0]) {
        int n = 0; while (a->cat->display[n] && n < cap - 1 && n < 95) { out[n] = a->cat->display[n]; n++; }
        out[n] = 0; return;
    }
    strip_ext(g->name, out, cap);
}

/* ---- UI-08: persistent favorites ------------------------------------------
 * Stored as frontend metadata through the hardware-qualified reserved-label
 * pipeline (save_storage: staging + readback + backup + commit sentinel) at
 * /luaport_usb/saves/_fefavs/0000000000000000/favorites.bin. NEVER a .sav or
 * .hdr, never /savedata0, never /luaport_usb/saves/gba/. Identity = (system,
 * REV3.21 art key) -- the same key the artwork and Recent Games use. Writes
 * run as loader-thread jobs; a USB-less build keeps favorites for the
 * session only and the UI says so. */
#define FAV_LABEL "_fefavs"
#define FAV_GID   "0000000000000000"
#define FAV_FILE  "favorites.bin"
static ui_favs_t g_favs;
static int  g_fav_store;                    /* 1 = USB-backed, 0 = this session only */
static const char *g_fav_load_note = "not loaded";
static int  g_fav_dirty, g_fav_inflight, g_fav_failed, g_fav_fail_ack;
static volatile int g_fav_job_done = 1;
static u8   g_fav_buf[UI_FAV_FILE_MAX];
static u8   g_fav_scratch[8192];
static u32  g_fav_buf_n;
static int  g_fav_idx[UI_FAV_MAX];          /* index in its system's library cache, -1 = ROM not found / not scanned */
static int  g_fav_resolve;                  /* 1: recompute g_fav_idx */
static int  g_fav_first;                    /* first card shown in the Favorites row */
static ui_jump_gate_t g_jump;               /* UI-05: L2/R2 vs the exit chord */
static struct { void *G, *D; u64 nonce; int rc; u32 bytes; u64 us; } g_fav_job;
static void fav_write_job(void *arg) {
    (void)arg; u64 t0 = plat_time_us();
    luaport_save_result_t r; __builtin_memset(&r, 0, sizeof r);
    g_fav_job.rc = luaport_save_write_reserved(g_fav_job.G, g_fav_job.D, FAV_LABEL, FAV_GID, FAV_FILE,
                                               g_fav_buf, g_fav_buf_n, g_fav_scratch, sizeof g_fav_scratch, g_fav_job.nonce, &r);
    g_fav_job.us = plat_time_us() - t0;
    __atomic_store_n(&g_fav_job_done, 1, __ATOMIC_RELEASE);
}
/* post the pending write when the loader's job slot is free; collect a finished one. Call once per frame. */
static void fav_collect(void) {
    if (g_fav_inflight && __atomic_load_n(&g_fav_job_done, __ATOMIC_ACQUIRE)) {
        g_fav_inflight = 0;
        g_fav_failed = g_fav_job.rc != LPS_OK;
        if (!g_fav_failed) g_fav_fail_ack = 0;
        printf("FAVORITES: write %s (rc %d, %u bytes, %d favorites, %lu us)\n", g_fav_failed ? "FAILED" : "committed", g_fav_job.rc, (unsigned)g_fav_job.bytes, g_favs.n, (unsigned long)g_fav_job.us);
    }
}
/* synchronous flush on the render thread (Play press): wait for a running write, then write what is still pending */
static void fav_flush_sync(void *G, void *D) {
    if (!g_fav_store) return;
    void *us = (g_fav_inflight || g_fav_dirty) ? SYM(G, D, LIBKERNEL_HANDLE, "sceKernelUsleep") : 0;
    for (int w = 0; w < 200 && g_fav_inflight && !__atomic_load_n(&g_fav_job_done, __ATOMIC_ACQUIRE); w++) if (us) NC(G, us, 5000, 0, 0, 0, 0, 0);
    fav_collect();
    if (!g_fav_dirty || g_fav_inflight) return;
    int n = ui_favs_serialize(&g_favs, g_fav_buf, sizeof g_fav_buf);
    if (n <= 0) { g_fav_dirty = 0; g_fav_failed = 1; return; }
    g_fav_buf_n = (u32)n; g_fav_job.G = G; g_fav_job.D = D; g_fav_job.nonce = plat_time_us() ^ 0xFA7F00Dull; g_fav_job.bytes = (u32)n;
    g_fav_dirty = 0; g_fav_inflight = 1; __atomic_store_n(&g_fav_job_done, 0, __ATOMIC_RELEASE);
    fav_write_job(0);                                                           /* the same function, on this thread */
    fav_collect();
}
static void fav_service(void *G, void *D) {
    fav_collect();
    if (!g_fav_store || !g_fav_dirty || g_fav_inflight || !artc_job_done()) return;
    int n = ui_favs_serialize(&g_favs, g_fav_buf, sizeof g_fav_buf);
    if (n <= 0) { g_fav_dirty = 0; g_fav_failed = 1; printf("FAVORITES: serialize refused -- not written\n"); return; }
    g_fav_buf_n = (u32)n; g_fav_job.G = G; g_fav_job.D = D; g_fav_job.nonce = plat_time_us() ^ 0xFA7F00Dull; g_fav_job.bytes = (u32)n;
    __atomic_store_n(&g_fav_job_done, 0, __ATOMIC_RELEASE);
    if (artc_post_job(fav_write_job, 0)) { g_fav_inflight = 1; g_fav_dirty = 0; }
    else __atomic_store_n(&g_fav_job_done, 1, __ATOMIC_RELEASE);
}
static void fav_load(void *G, void *D) {
    ui_favs_clear(&g_favs);
#if GUIREV2_USB_MOUNT_ENABLE
    if (!luaport_storage_usb_root()) { g_fav_store = 0; g_fav_load_note = "USB not mounted -- favorites last for this session"; printf("FAVORITES: %s\n", g_fav_load_note); return; }
    g_fav_store = 1;
    u32 got = 0;
    int rc = luaport_save_read_reserved(G, D, FAV_LABEL, FAV_GID, FAV_FILE, g_fav_buf, sizeof g_fav_buf, &got);
    if (rc == LPS_ERR_NOT_FOUND) g_fav_load_note = "no favorites file yet";
    else if (rc != LPS_OK) g_fav_load_note = "favorites file unreadable -- starting empty";
    else if (!ui_favs_parse(&g_favs, g_fav_buf, got)) g_fav_load_note = "favorites file invalid -- starting empty (replaced on the next change)";
    else g_fav_load_note = "loaded";
    printf("FAVORITES: %s (rc %d, %u bytes, %d favorites)\n", g_fav_load_note, rc, (unsigned)got, g_favs.n);
#else
    (void)G; (void)D; g_fav_store = 0; g_fav_load_note = "USB support not built in -- favorites last for this session";
    printf("FAVORITES: %s\n", g_fav_load_note);
#endif
    g_fav_resolve = 1;
}
/* FABLE V1 BEGIN A1 audio: remembered volumes (declarations) */
#if GUIREV2_FABLE_V1 && GUIREV2_N64_FRONTEND
static u8  g_fv1_aud[4];                        /* what the settings file holds: music / 2, sfx / 2, mute bits, 0xA5 */
static int g_fv1_set_ok;                        /* the settings file was read and passed its checks */
static int  fv1_aud_dirty(void);
static void fv1_aud_stamp(u8 *f, size_t n);
#endif
/* FABLE V1 END */
/* N64FE BACKEND BEGIN graphics settings storage */
#if GUIREV2_N64_FRONTEND
/* Per-game graphics settings (fe_gfx_settings.c): read once at frontend entry, written by a loader-thread job after a
 * change -- the favorites pattern, same reserved-label storage (staging + read-back + commit sentinel), its own label
 * "_fegfx", its own buffers. The frontend is re-entered fresh after every game, so a change must be on the drive before
 * Play: Play waits for a pending write (as it does for favorites). Without USB the choices last until the next launch. */
#define GFX_GID  "0000000000000000"
#define GFX_FILE "settings.bin"
static int  g_gfx_store, g_gfx_inflight, g_gfx_failed;
static volatile int g_gfx_job_done = 1;
static u8   g_gfx_buf[FE_GFX_FILE_MAX], g_gfx_scratch[8192];
static u32  g_gfx_buf_n;
static struct { void *G, *D; u64 nonce; int rc; u64 us; } g_gfx_job;
static void gfx_write_job(void *arg) {
    (void)arg; u64 t0 = plat_time_us();
    luaport_save_result_t r; __builtin_memset(&r, 0, sizeof r);
    g_gfx_job.rc = luaport_save_write_reserved(g_gfx_job.G, g_gfx_job.D, FE_GFX_LABEL, GFX_GID, GFX_FILE,
                                               g_gfx_buf, g_gfx_buf_n, g_gfx_scratch, sizeof g_gfx_scratch, g_gfx_job.nonce, &r);
    g_gfx_job.us = plat_time_us() - t0;
    __atomic_store_n(&g_gfx_job_done, 1, __ATOMIC_RELEASE);
}
static void gfx_collect(void) {
    if (g_gfx_inflight && __atomic_load_n(&g_gfx_job_done, __ATOMIC_ACQUIRE)) {
        g_gfx_inflight = 0; g_gfx_failed = g_gfx_job.rc != LPS_OK;
        printf("GRAPHICS SETTINGS: write %s (rc %d, %u bytes, %u games, %lu us)\n", g_gfx_failed ? "FAILED" : "committed",
               g_gfx_job.rc, (unsigned)g_gfx_buf_n, fe_gfx_count(), (unsigned long)g_gfx_job.us);
    }
}
/* 1 = nothing pending; posts the pending write when the loader's job slot is free (never while favorites are written) */
static int gfx_service(void *G, void *D) {
    gfx_collect();
/* FABLE V1 BEGIN A1 audio: a changed volume is a pending settings write */
#if GUIREV2_FABLE_V1
    if (!g_gfx_store || !(fe_gfx_dirty() || fv1_aud_dirty())) return !g_gfx_inflight;
#else
/* FABLE V1 END */
    if (!g_gfx_store || !fe_gfx_dirty()) return !g_gfx_inflight;
/* FABLE V1 BEGIN A1 audio: a changed volume is a pending settings write (end) */
#endif
/* FABLE V1 END */
    if (g_gfx_inflight || g_fav_inflight || !artc_job_done()) return 0;
    size_t n = fe_gfx_serialize(g_gfx_buf, sizeof g_gfx_buf);
    if (!n) { g_gfx_failed = 1; printf("GRAPHICS SETTINGS: serialize refused -- not written\n"); return 1; }
/* FABLE V1 BEGIN A1 audio: the volumes go into the file that is written */
#if GUIREV2_FABLE_V1
    fv1_aud_stamp(g_gfx_buf, n);
#endif
/* FABLE V1 END */
    g_gfx_buf_n = (u32)n; g_gfx_job.G = G; g_gfx_job.D = D; g_gfx_job.nonce = plat_time_us() ^ 0x6F3A11ull;
    __atomic_store_n(&g_gfx_job_done, 0, __ATOMIC_RELEASE);
    if (artc_post_job(gfx_write_job, 0)) { g_gfx_inflight = 1; return 0; }
    __atomic_store_n(&g_gfx_job_done, 1, __ATOMIC_RELEASE);
    return 0;
}
static void gfx_load(void *G, void *D) {
    fe_gfx_reset();
#if GUIREV2_USB_MOUNT_ENABLE
    if (!luaport_storage_usb_root()) { g_gfx_store = 0; printf("GRAPHICS SETTINGS: USB not mounted -- choices last until the next launch\n"); return; }
    g_gfx_store = 1;
    u32 got = 0;
    int rc = luaport_save_read_reserved(G, D, FE_GFX_LABEL, GFX_GID, GFX_FILE, g_gfx_buf, sizeof g_gfx_buf, &got);
    int pr = rc == LPS_OK ? fe_gfx_parse(g_gfx_buf, got) : 0;
    printf("GRAPHICS SETTINGS: %s (rc %d, %u bytes, %u games with a choice)\n", rc == LPS_ERR_NOT_FOUND ? "no settings file yet" :
           rc != LPS_OK ? "settings file unreadable -- every game on its defaults" : pr ? "settings file invalid -- every game on its defaults" : "loaded",
           rc, (unsigned)got, fe_gfx_count());
/* FABLE V1 BEGIN A1 audio: the settings file was read whole */
#if GUIREV2_FABLE_V1
    g_fv1_set_ok = rc == LPS_OK && !pr;
#endif
/* FABLE V1 END */
#else
    (void)G; (void)D; g_gfx_store = 0;
    printf("GRAPHICS SETTINGS: USB support not built in -- choices last until the next launch\n");
#endif
}
#endif
/* N64FE BACKEND END */
/* FABLE V1 BEGIN A1 audio: remembered volumes */
#if GUIREV2_FABLE_V1 && GUIREV2_N64_FRONTEND
static void fv1_aud_now(u8 *b) {
    b[0] = (u8)(amix_music_vol() >> 1); b[1] = (u8)(amix_sfx_vol() >> 1); b[2] = (u8)(amix_music_mute() | (amix_sfx_mute() << 1)); b[3] = 0xA5;
}
static int fv1_aud_dirty(void) { u8 b[4]; fv1_aud_now(b); return __builtin_memcmp(b, g_fv1_aud, 4) != 0; }
static void fv1_aud_stamp(u8 *f, size_t n) {    /* into the serialized file: the volumes, then the file's check word again */
    u32 h = 0x811C9DC5u;
    fv1_aud_now(g_fv1_aud); __builtin_memcpy(f + 8, g_fv1_aud, 4);
    for (size_t i = 0; i + 4 < n; i++) { h ^= f[i]; h *= 0x01000193u; }
    for (int i = 0; i < 4; i++) f[n - 4 + i] = (u8)(h >> (8 * i));
}
static void fv1_aud_load(void) {                /* once, after the settings file was read: the saved volumes, else 78 % / 35 % */
    const u8 *b = g_gfx_buf + 8;
    int saved = g_fv1_set_ok && b[3] == 0xA5 && b[0] <= 128 && b[1] <= 128;
    if (saved) __builtin_memcpy(g_fv1_aud, b, 4);
/* FABLE FE4 BEGIN F-3 F-4 factory volumes */
#if !GUIREV2_FE4
/* FABLE FE4 END */
    else { g_fv1_aud[0] = 100; g_fv1_aud[1] = 45; g_fv1_aud[2] = 0; g_fv1_aud[3] = 0xA5; }     /* 200 / 256 = 78 %, 90 / 256 = 35 % */
/* FABLE FE4 BEGIN F-3 F-4 factory volumes (end) */
#else
    else { g_fv1_aud[0] = 60; g_fv1_aud[1] = 112; g_fv1_aud[2] = 0; g_fv1_aud[3] = 0xA5; }     /* F-3 music 120 / 256 = 46 %, F-4 sounds 224 / 256 = 87 %; only when nothing is saved */
#endif
/* FABLE FE4 END */
    amix_set_music_vol(g_fv1_aud[0] * 2); amix_set_sfx_vol(g_fv1_aud[1] * 2);
    amix_set_music_mute(g_fv1_aud[2] & 1); amix_set_sfx_mute((g_fv1_aud[2] >> 1) & 1);
    printf("AUDIO: volumes %s: music %d sfx %d of 256, mutes %d\n", saved ? "restored" : "default", amix_music_vol(), amix_sfx_vol(), g_fv1_aud[2]);
}
#endif
/* FABLE V1 END */
/* mark the library's items that are favorites (once per scan / cache load) */
static void fav_sync_lib(library_t *lib, int sys) {
    if (!lib || !lib->items) return;
    for (int i = 0; i < lib->n_games; i++) {
        if (ui_favs_find(&g_favs, sys, lib->items[i].art_key) >= 0) lib->items[i].flags |= LIB_ITEM_FAV;
        else lib->items[i].flags &= (u8)~LIB_ITEM_FAV;
    }
}
static u8 g_lib_favsync[8];                 /* review R3: 1 once a cache's items carry their favorite flags */
static void lib_cache_favsync(library_t *cache, int ci) {
    if (ci < 0 || ci >= 8 || g_lib_favsync[ci]) return;
    fav_sync_lib(cache, ci); g_lib_favsync[ci] = 1; g_fav_resolve = 1;
}
static int game_is_fav(const library_t *lib, int i) { return lib && lib->items && i >= 0 && i < lib->n_games && (lib->items[i].flags & LIB_ITEM_FAV); }

static int g_page_baked;                    /* 1 when the frame started from the baked page plate */
/* Recent Games (REV3.12h): the games the player actually dwelt on this session
 * (>= 0.5 s focused on a page), most recent first. No launch history exists
 * yet, so this is browsing recency and the dashboard says so. */
typedef struct { int ci; u64 key; char name[GAME_NAME_MAX + 1]; u32 accent; const artc_meta_t *cat; } recent_t;
static recent_t g_recent[5]; static int g_recent_n;
static int g_rec_ci = -1, g_rec_fc = -1, g_rec_frames;
static void recent_push(int ci, const game_entry_t *g, const game_art_t *a) {
    int at = g_recent_n;
    for (int i = 0; i < g_recent_n; i++) if (g_recent[i].ci == ci && g_recent[i].key == a->key) { at = i; break; }
    if (at == 0 && g_recent_n > 0) return;                                      /* already the most recent */
    if (at == g_recent_n) { if (g_recent_n < 5) g_recent_n++; else at = 4; }
    for (int i = at; i > 0; i--) g_recent[i] = g_recent[i - 1];
    g_recent[0].ci = ci; g_recent[0].key = a->key; g_recent[0].accent = g->accent; g_recent[0].cat = a->cat;
    int n = 0; while (g->name[n] && n < GAME_NAME_MAX) { g_recent[0].name[n] = g->name[n]; n++; } g_recent[0].name[n] = 0;
}
static void recent_track(int screen_is_page, int ci, int fc, const library_t *lib) {
    if (!screen_is_page || !lib || fc < 0 || fc >= lib->n_games) { g_rec_ci = -1; g_rec_fc = -1; g_rec_frames = 0; return; }
    if (ci != g_rec_ci || fc != g_rec_fc) { g_rec_ci = ci; g_rec_fc = fc; g_rec_frames = 0; return; }
    if (++g_rec_frames == 30) recent_push(ci, GE(lib, fc), GA(lib, fc));  /* half a second of dwell */
}
static flow3d_style_t g_st_gloss, g_st_sel, g_st_ph, g_st_far;   /* case materials (built once) */
static uint32_t g_t_ms;                     /* frame clock for the light sweep */

static void draw_reflection(fb_t *fb, int x, int w, int y_bottom, int rows, int alpha0);   /* defined with the shelf helpers below */
/* FABLE FE4 BEGIN F-5 masked reflection and artwork corners (declarations) */
#if GUIREV2_FE4
static void fe4_reflection(fb_t *fb, int x, int w, int y_bottom, int rows, int alpha0, int r);
/* F-5: the artwork of a rounded card follows the card's shape. The picture is blitted as a rectangle (x, y, w, h); the
   pixels of that rectangle outside a radius-r rounded rectangle are given back to the card's own fill gradient
   (card_y / card_h / top / bot, as fill_round_vgrad paints it), the boundary pixel by coverage. A few hundred pixels
   per card, no buffer. */
static void fe4_round_art(fb_t *fb, int x, int y, int w, int h, int r, int card_y, int card_h, uint32_t top, uint32_t bot) {
    if (w <= 0 || h <= 0 || card_h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    for (int row = 0; row < h; row++) {
        if (row == r && h - r > r) { row = h - r - 1; continue; }             /* only the corner rows */
        int py = y + row; if (py < 0 || py >= fb->h) continue;
        int e = fe4_edge256(r, row, h), k = e >> 8, f = e & 255;
        uint32_t c = 0xFF000000u | lerp_rgb_q8(top & 0x00FFFFFFu, bot & 0x00FFFFFFu, ((py - card_y) * 256) / card_h);
        uint32_t *p = fb->pixels + (ptrdiff_t)py * fb->pitch;
        for (int i = 0; i < k; i++) {
            int lx = x + i, rx = x + w - 1 - i;
            if (lx >= 0 && lx < fb->w) p[lx] = c;
            if (rx >= 0 && rx < fb->w) p[rx] = c;
        }
        if (f) {
            int lx = x + k, rx = x + w - 1 - k; uint32_t ca = argb_with_alpha(c, (uint8_t)f);
            if (lx >= 0 && lx < fb->w) blend_px(&p[lx], ca);
            if (rx > lx && rx >= 0 && rx < fb->w) blend_px(&p[rx], ca);
        }
    }
}
#endif
/* FABLE FE4 END */
/* one landscape card: screenshot (or cover) filling the card, bottom fade, title, system badge bottom-left (reference layout) */
static void draw_game_card(fb_t *fb, int cx, int cy, int cw, int ch, int sys, const game_entry_t *g, const game_art_t *a, const consumer_row *scr)
{
    fill_round_vgrad(fb, cx, cy, cw, ch, 14, 0xFF000000u | lerp_rgb_q8(0x182250u, g->accent & 0x00FFFFFFu, 70), 0x0A1028u);
    int ca; const asset_img_t *im = art_image(sys, a, ARTC_SN, &ca);
    if (!im) im = art_image(sys, a, ARTC_BX, &ca);
    if (im) {
        int dw = cw - 8, dh = (int)im->h * dw / (int)im->w;                         /* fill the width, crop the height */
        if (dh < ch - 8) { dh = ch - 8; dw = (int)im->w * dh / (int)im->h; }
        int ox = cx + 4 + (cw - 8 - dw) / 2, oy = cy + 4 + (ch - 8 - dh) / 2;
        /* UI-08: the card may sit partly off-screen while the dashboard scrolls -- clip the sub-view to the frame */
        int sy0 = cy + 4, sy1 = cy + ch - 4; if (sy0 < 0) sy0 = 0; if (sy1 > fb->h) sy1 = fb->h;
        if (sy1 > sy0) {
            fb_t sub = { .pixels = fb->pixels + (ptrdiff_t)sy0 * fb->pitch + (cx + 4), .w = cw - 8, .h = sy1 - sy0, .pitch = fb->pitch };
            asset_blit_nn(&sub, im, ox - (cx + 4), oy - sy0, dw, dh, (u8)(ca > 255 ? 255 : ca));
        }
    } else {
        gui_draw_glow(fb, cx + 70, cy + 50, 60, argb_with_alpha(g->accent, 0x70), 0);
    }
    for (int k = 0; k < 4; k++)                                                 /* bottom fade in four steps (cheap, soft) */
        gui_draw_panel(fb, cx + 4, cy + ch - 60 + k * 14, cw - 8, 14, 1, argb_with_alpha(0x060A1Cu, (u8)(0x50 + k * 0x30)), 0);
    char nm[96]; game_title(g, a, nm, sizeof nm);
    ui_text_wrapped(fb, TK_SMALL, cx + 16, cy + ch - 56, cw - 32, nm, C_TEXT, 1);
    int bw = ui_text_w(TK_SMALL, scr->code) + 30;                               /* badge: accent dot + system code, bottom-left */
    draw_ring_panel(fb, cx + 12, cy + ch - 32, bw, 22, 11, 0xC0101838u, argb_with_alpha(scr->accent, 0x80), 1);
    draw_disc(fb, cx + 12 + 11, cy + ch - 21, 4, scr->accent | 0xFF000000u);
    ui_text(fb, TK_SMALL, cx + 12 + 22, cy + ch - 31, scr->code, C_TEXT);
/* FABLE FE4 BEGIN F-5 card artwork corners; F-7 card outline */
#if !GUIREV2_FE4
/* FABLE FE4 END */
    round_outline(fb, cx, cy, cw, ch, 14, 1, 0x30FFFFFFu);
/* FABLE FE4 BEGIN F-5 card artwork corners; F-7 card outline (end) */
#else
    fe4_round_art(fb, cx + 4, cy + 4, cw - 8, ch - 8, 10, cy, ch, 0xFF000000u | lerp_rgb_q8(0x182250u, g->accent & 0x00FFFFFFu, 70), 0x0A1028u);
    round_outline_aa(fb, cx, cy, cw, ch, 14, 1, 0x30FFFFFFu);
#endif
/* FABLE FE4 END */
    gui_draw_panel(fb, cx + 14, cy + ch - 2, cw - 28, 1, 1, 0x60FFFFFFu, 0);                            /* REV3.12m: lit bottom edge where the card meets the floor */
    gui_draw_glow(fb, cx + cw / 2, cy + ch + 14, 84, argb_with_alpha(g->accent, 0x3C), 0);       /* the card's colour pooling on the floor (REV3.12m: wider, stronger) ... */
/* FABLE FE4 BEGIN F-5 card reflection follows the card */
#if !GUIREV2_FE4
/* FABLE FE4 END */
    draw_reflection(fb, cx, cw, cy + ch, 56, 0xA8);                                 /* ... under a deeper, stronger mirror (REV3.12k 44 @0x90; REV3.12i 30 @0x58) */
/* FABLE FE4 BEGIN F-5 card reflection follows the card (end) */
#else
    fe4_reflection(fb, cx, cw, cy + ch, 56, 0xA8, 14);
#endif
/* FABLE FE4 END */
}
/* UI-08: focus ring for a dashboard card (same blue-white neon as the tiles) */
static void draw_card_focus(fb_t *fb, int x, int y, int w, int h) {
    int pulse = 200 + ((g_pulse_q14 + 16384) * 56 >> 15);
    { u64 th0 = plat_time_us(); flow3d_halo_fine(1); flow3d_halo_rrect(fb, x, y, w, h, 14, 30, GLOW_CORE, GLOW_HALO_DASH, (uint32_t)pulse); flow3d_halo_fine(0); g_halo_us += plat_time_us() - th0; }
    round_outline_aa(fb, x, y, w, h, 14, 2, argb_with_alpha(GLOW_CORE, (uint8_t)((0xC8 * pulse) >> 8)));
}
static void draw_row_chevron(fb_t *fb, int x, int cy, const char *s) { draw_disc(fb, x + 20, cy, 22, 0xB0121C44u); ui_text(fb, TK_UI, x + 12, cy - 14, s, C_TEXT); }
#define DASH_CW 300
#define DASH_CH 160
#define DASH_GAP 18
#define DASH_ROW_CARDS 5
#define DASH_FAV_DY    322              /* Favorites label below the Recent/Library row's label */
#define DASH_SCROLL_FAVS 262            /* dashboard scroll that shows the whole Favorites row above the footer */
/* returns the number of focusable cards in the row; sel = focused card or -1 */
static int draw_library_strip(fb_t *fb, int x, int y, int w, const library_t *lib, const consumer_row *cr, int sel)
{
    int cw = DASH_CW, ch = DASH_CH, gap = DASH_GAP; (void)w;
    if (g_recent_n > 0) {                                                       /* REV3.12h: the reference's bottom "Recent Games" section, from real browsing recency */
        draw_section_label(fb, x, y, "Recent Games", "Continue where you left off  -  the games you browsed this session", cr->accent);
        int cy = y + 92;
        for (int i = 0; i < g_recent_n; i++) {
            const recent_t *r = &g_recent[i];
            game_entry_t ge; int n = 0; while (r->name[n]) { ge.name[n] = r->name[n]; n++; } ge.name[n] = 0; ge.size = 0; ge.accent = r->accent; ge.dir = 0; ge.filename[0] = 0;
            game_art_t ga; ga.key = r->key; ga.cat = r->cat;
            if (i == sel) draw_card_focus(fb, x + i * (cw + gap), cy, cw, ch);
            draw_game_card(fb, x + i * (cw + gap), cy, cw, ch, r->ci, &ge, &ga, &g_consumers[r->ci]);
        }
        return g_recent_n;
    }
    char sub[120]; int si = 0;
    if (lib && lib->n_games > 0) {
        si += fmt_u(sub + si, lib->n_games);
        for (const char *g = lib->n_games == 1 ? " game  -  press X to open the " : " games  -  press X to open the "; *g; g++) sub[si++] = *g;
        for (const char *g = cr->sub; *g && si < 110; g++) sub[si++] = *g;
        for (const char *g = " page"; *g && si < 118; g++) sub[si++] = *g;
    } else {
        for (const char *g = "No games found for this system yet"; *g && si < 110; g++) sub[si++] = *g;
    }
    sub[si] = 0;
    draw_section_label(fb, x, y, "Game Library", sub, cr->accent);

    int cy = y + 92;
    if (!lib || lib->n_games == 0) {
        fill_round_vgrad(fb, x, cy, 820, ch, 18, 0x182250u, 0x0C1230u);
/* FABLE FE4 BEGIN F-7 empty library panel outline */
#if !GUIREV2_FE4
/* FABLE FE4 END */
        round_outline(fb, x, cy, 820, ch, 18, 1, 0x40FFFFFFu);
/* FABLE FE4 BEGIN F-7 empty library panel outline (end) */
#else
        round_outline_aa(fb, x, cy, 820, ch, 18, 1, 0x40FFFFFFu);
#endif
/* FABLE FE4 END */
        const char *m = (lib && !lib->resolved) ? "Library scanning is currently unavailable."
                                                : "No games for this system yet.";
        ui_text(fb, TK_UI, x + 24, cy + 40, m, C_AMBER);
        ui_text(fb, TK_SMALL, x + 24, cy + 86, "Add games to your library", C_TEXT_DIM);
        return 0;
    }
    int n = lib->n_games; if (n > DASH_ROW_CARDS) n = DASH_ROW_CARDS;
    for (int i = 0; i < n; i++) {
        if (i == sel) draw_card_focus(fb, x + i * (cw + gap), cy, cw, ch);
        draw_game_card(fb, x + i * (cw + gap), cy, cw, ch, g_cur_sys, GE(lib, i), GA(lib, i), cr);
    }
    if (lib->n_games > DASH_ROW_CARDS) draw_row_chevron(fb, x + DASH_ROW_CARDS * (cw + gap) + 8, cy + ch / 2, ">");
    return n;
}
static int sin_q14(int deg) {                     /* Bhaskara I, integer degrees -> -16384..16384 */
    deg %= 360; if (deg < 0) deg += 360;
    int neg = deg >= 180; if (neg) deg -= 180;
    int p = deg * (180 - deg);
    int v = (int)((4LL * p * 16384) / (40500 - p));
    return neg ? -v : v;
}
/* C3: "more below" cue -- a small capsule with a gently bobbing chevron, centred just above the footer bar,
   to the right of the Favorites label (which starts at x 48). a = 0..256 (fades out as the dashboard scrolls). */
static void draw_scroll_cue(fb_t *fb, int y_bottom, int a, uint32_t t_ms) {
    if (a <= 0) return;
    int bob = (sin_q14((int)((t_ms * 360u / 1600u) % 360u)) * 4) >> 14;     /* +-4 px, 1.6 s period */
    const char *t = "Favorites";
    int tw = ui_text_w(TK_SMALL, t), w = tw + 62, h = 32, x = (fb->w - w) / 2, y = y_bottom - h - 10 + bob;
    gui_draw_glow(fb, x + w / 2, y + h / 2, 70, al(argb_with_alpha(C_VIOLET, 0x30), a), 0);
    draw_ring_panel(fb, x, y, w, h, 16, al(0xB4121A40u, a), al(0x80A8B4FFu, a), 1);
    ui_text(fb, TK_SMALL, x + 18, y + h / 2 - ui_line_h(TK_SMALL) / 2, t, al(C_TEXT_SOFT, a));
    int cx = x + 18 + tw + 20, cy = y + h / 2 - 3;
    uint32_t ink = al(0xFFDCE2FFu, a);
    glyph_line(fb, cx - 7, cy - 1, cx, cy + 6, ink); glyph_line(fb, cx, cy + 6, cx + 7, cy - 1, ink);
}
/* UI-08: the Favorites row (every system), horizontally scrolled to keep the focused card visible */
static void draw_favorites_strip(fb_t *fb, int x, int y, int sel)
{
    int cw = DASH_CW, ch = DASH_CH, gap = DASH_GAP;
    const char *sub = g_fav_store ? "Your starred games from every system  -  saved to USB" : "Your starred games  -  kept for this session (USB storage unavailable)";
    draw_section_label(fb, x, y, "Favorites", sub, C_AMBER);
    int cy = y + 92;
    if (g_favs.n == 0) {
        fill_round_vgrad(fb, x, cy, 820, ch, 18, 0x1A2050u, 0x0C1230u);
/* FABLE FE4 BEGIN F-7 empty favorites panel outline */
#if !GUIREV2_FE4
/* FABLE FE4 END */
        round_outline(fb, x, cy, 820, ch, 18, 1, sel >= 0 ? 0x90BFE8FFu : 0x40FFFFFFu);
/* FABLE FE4 BEGIN F-7 empty favorites panel outline (end) */
#else
        round_outline_aa(fb, x, cy, 820, ch, 18, 1, sel >= 0 ? 0x90BFE8FFu : 0x40FFFFFFu);
#endif
/* FABLE FE4 END */
        ui_text(fb, TK_UI, x + 24, cy + 40, "No favorites yet", C_TEXT);
        ui_text(fb, TK_SMALL, x + 24, cy + 86, "Open a game, choose Favorite, and it will wait for you here.", C_TEXT_DIM);
        return;
    }
    if (sel >= 0) { if (sel < g_fav_first) g_fav_first = sel; if (sel >= g_fav_first + DASH_ROW_CARDS) g_fav_first = sel - DASH_ROW_CARDS + 1; }
    if (g_fav_first > g_favs.n - DASH_ROW_CARDS) g_fav_first = g_favs.n - DASH_ROW_CARDS;
    if (g_fav_first < 0) g_fav_first = 0;
    for (int k = 0; k < DASH_ROW_CARDS && g_fav_first + k < g_favs.n; k++) {
        int i = g_fav_first + k, cx = x + k * (cw + gap);
        const ui_fav_t *f = &g_favs.e[i];
        int sys = f->sys < (u8)(N_CONSUMERS - 1) ? f->sys : 0;
        game_entry_t ge; str_copy(ge.name, sizeof ge.name, f->name); ge.size = 0; ge.accent = library_accent_for(f->name); ge.dir = 0; ge.filename[0] = 0;
        game_art_t ga; ga.key = f->key; ga.cat = artc_meta(sys, f->key);
        if (i == sel) draw_card_focus(fb, cx, cy, cw, ch);
        draw_game_card(fb, cx, cy, cw, ch, sys, &ge, &ga, &g_consumers[sys]);
        if (g_fav_idx[i] < 0) {                                                   /* missing / disconnected ROM: honest, not hidden */
            gui_draw_panel(fb, cx + 2, cy + 2, cw - 4, ch - 4, 12, 0x90060A1Cu, 0);
            const char *t = "ROM NOT FOUND"; int tw = ui_text_w(TK_SMALL, t) + 18;
            draw_ring_panel(fb, cx + cw - tw - 12, cy + 12, tw, 24, 12, 0x60F2B45Au, 0xC0F2B45Au, 1);
            ui_text(fb, TK_SMALL, cx + cw - tw - 3, cy + 13, t, C_WHITE);
        }
    }
    if (g_fav_first > 0) draw_row_chevron(fb, x - 54, cy + ch / 2, "<");
    if (g_fav_first + DASH_ROW_CARDS < g_favs.n) draw_row_chevron(fb, x + DASH_ROW_CARDS * (cw + gap) + 8, cy + ch / 2, ">");
}

/* ======================================================= REV3.11 PAGES ==== */
static inline uint32_t al(uint32_t c, int pa) { return argb_with_alpha(c, (uint8_t)(((c >> 24) * (uint32_t)pa) >> 8)); }
static int32_t ease_out_q8(int32_t p) { if (p < 0) p = 0; if (p > 256) p = 256; return 256 - (((256 - p) * (256 - p)) >> 8); }
/* N64FE UI BEGIN ui glue: picker scroll + graphics row (ui/fe_ui_draw.inc) */
#if GUIREV2_N64_FRONTEND
#include "fe_ui_draw.inc"
#endif
/* N64FE UI END */

/* ---- UI-08 helpers: toggle + resolve favorites against the library caches -- */
static void fav_toggle(library_t *lib, int ci, int idx, uint32_t t_ms) {
    if (!lib || idx < 0 || idx >= lib->n_games) return;
    char nm[96]; game_title(GE(lib, idx), GA(lib, idx), nm, sizeof nm);
    u64 key = lib->items[idx].art_key;
    int pos = ui_favs_find(&g_favs, ci, key);
    int r = ui_favs_toggle(&g_favs, ci, key, nm);
    if (r < 0) { notice_show(t_ms, "Favorites are full", "Remove a favorite before adding another (up to 256).", 0); return; }
    if (r == 1) { for (int k = g_favs.n - 1; k > 0; k--) g_fav_idx[k] = g_fav_idx[k - 1]; g_fav_idx[0] = idx; lib->items[idx].flags |= LIB_ITEM_FAV; }
    else if (pos >= 0) { for (int k = pos; k < g_favs.n; k++) g_fav_idx[k] = g_fav_idx[k + 1]; lib->items[idx].flags &= (u8)~LIB_ITEM_FAV; }
    g_fav_dirty = g_fav_store;
    fav_sync_lib(lib, ci);                                                      /* review R1: every copy of this game (USB + /temp0) shows the same state */
    printf("FAVORITES: %s %s (system %d, key %016llx) -- %d favorites, %s\n", r == 1 ? "added" : "removed", nm, ci,
           (unsigned long long)key, g_favs.n, g_fav_store ? "write queued" : "this session only");
}
/* index of every favorite in its system's READY cache (-1: not in the library now) */
static void fav_resolve_all(void) {
    for (int ci = 0; ci < LIB_CACHE_MAX && ci < 8; ci++)
        if (__atomic_load_n(&g_lib_state[ci], __ATOMIC_ACQUIRE) == LIB_CACHE_READY && !g_lib_favsync[ci]) { fav_sync_lib(&g_lib_cache[ci], ci); g_lib_favsync[ci] = 1; }
    for (int i = 0; i < g_favs.n; i++) {
        int sys = g_favs.e[i].sys;
        g_fav_idx[i] = (sys < LIB_CACHE_MAX && __atomic_load_n(&g_lib_state[sys], __ATOMIC_ACQUIRE) == LIB_CACHE_READY)
                     ? library_find_key(&g_lib_cache[sys], g_favs.e[i].key) : -1;
    }
    g_fav_resolve = 0;
}

/* ---- UI-03: the animated shutdown overlay (~6 s; status text is the real task state) ---- */
static void draw_exit_overlay(fb_t *fb, uint32_t t_ms) {
    if (g_exit.phase == UIX_IDLE) return;
    int p_dim = ease_out_q8(ui_exit_progress_q8(&g_exit, t_ms, 0, 900));
    int fade = ui_exit_fade_q8(&g_exit, t_ms);
    int keep = 256 - ((p_dim * 196) >> 8);                                      /* dashboard elements recede ... */
    dim_frame(fb, (keep * (256 - fade)) >> 8);                                  /* ... and the final fade is folded into the same pass */
    if (fade >= 256) return;                                                    /* fully black: nothing else to draw */
    int vis = 256 - fade;
    int p_move = ease_out_q8(ui_exit_progress_q8(&g_exit, t_ms, 250, 1500));
    int lw = ui_text_w(TK_TITLE, "LUAp0rt"), lh = ui_line_h(TK_TITLE);
    int tx = (fb->w - lw) / 2, ty = fb->h / 2 - 80;
    int x = 48 + ((tx - 48) * p_move >> 8), y = 24 + ((ty - 24) * p_move >> 8);
    int cx = x + lw / 2, cy = y + lh / 2;
    uint32_t dt = t_ms - g_exit.t0;
    int pulse = 200 + ((g_pulse_q14 + 16384) * 56 >> 15);
    int ea = (p_move * vis) >> 8;
    gui_draw_glow(fb, cx, cy, 240, al(argb_with_alpha(C_VIOLET, (uint8_t)((0x46 * pulse) >> 8)), ea), 0);   /* blue/purple energy */
    gui_draw_glow(fb, cx, cy, 140, al(argb_with_alpha(C_BLUE, 0x50), ea), 0);
    for (int k = 0; k < 2; k++) {                                               /* two sparks orbiting the logo */
        int ang = (int)((dt * 360u / 2400u) % 360u) + k * 180;
        int ox = cx + ((lw / 2 + 70) * sin_q14(ang + 90) >> 14), oy = cy + (34 * sin_q14(ang) >> 14);
        gui_draw_glow(fb, ox, oy, 30, al(argb_with_alpha(GLOW_HALO, 0xB0), ea), 0);
        draw_disc(fb, ox, oy, 3, al(GLOW_CORE | 0xFF000000u, ea));
    }
    ui_text(fb, TK_TITLE, x, y, "LUAp0rt", al(C_WHITE, vis));
    int ts = (ui_exit_progress_q8(&g_exit, t_ms, 1100, 500) * vis) >> 8;
    if (ts > 0) {
/* FABLE V1 BEGIN F4 words: the closing screen */
#if GUIREV2_FABLE_V1
        const char *dest = g_exit.kind == EXK_HOME ? "Returning to PS5 Home" : "Returning to your PS5 game";
#else
/* FABLE V1 END */
        const char *dest = g_exit.kind == EXK_HOME ? "Returning to PS5 Home" : "Returning to the host application";
/* FABLE V1 BEGIN F4 words: the closing screen (end) */
#endif
/* FABLE V1 END */
        const char *st = ui_exit_status(&g_exit);
        int dw = ui_text_w(TK_UI, dest), sw = ui_text_w(TK_SMALL, st);
        ui_text(fb, TK_UI, (fb->w - dw) / 2, ty + lh + 40, dest, al(C_TEXT, ts));
        ui_text(fb, TK_SMALL, (fb->w - sw) / 2, ty + lh + 84, st, al(C_TEXT_SOFT, ts));
    }
}


/* ---- per-game artwork cache: resolved after each scan, never per frame -- */

static int fmt_size(char *out, u64 bytes) {
    int n = 0;
    if (bytes == 0) { const char *u = "size unavailable"; while (*u) out[n++] = *u++; out[n] = 0; return n; }
    if (bytes >= 1048576ull) { u64 t = bytes * 10 / 1048576ull; n += fmt_u(out + n, (int)(t / 10)); out[n++] = '.'; out[n++] = (char)('0' + (int)(t % 10)); out[n++] = ' '; out[n++] = 'M'; out[n++] = 'B'; }
    else { n += fmt_u(out + n, (int)(bytes / 1024)); out[n++] = ' '; out[n++] = 'K'; out[n++] = 'B'; }
    out[n] = 0; return n;
}
static int pill(fb_t *fb, int x, int y, const char *s, uint32_t c, int pa) {
    int w = ui_text_w(TK_SMALL, s) + 18;
    draw_ring_panel(fb, x, y, w, 26, 13, al(argb_with_alpha(c, 0x30), pa), al(argb_with_alpha(c, 0xA0), pa), 1);
    ui_text(fb, TK_SMALL, x + 9, y + 2, s, al(C_TEXT, pa));
    return x + w + 10;
}
static void fog_draw_timed(fb_t *fb, int tier) {
    u64 t0 = plat_time_us(); fog_draw(fb, tier); g_fog_us += plat_time_us() - t0;
}

/* ---- Image 3: cover-flow --------------------------------------------------- */
static int flow_scale_q8(int32_t ad_q8) {
    if (ad_q8 <= 256) return 256 - ((256 - 184) * ad_q8 >> 8);
    if (ad_q8 <= 512) return 184 - (36 * (ad_q8 - 256) >> 8);
    if (ad_q8 <= 768) return 148 - (20 * (ad_q8 - 512) >> 8);
    return 124;
}
static int flow_spacing(const consumer_row *cr) {
    return ((cr->front_w + 46) * 200) >> 8;     /* ~0.78 of the centre case width (system case shape) */
}
/* glossy floor: mirror the case's base below it, fading out (reads the
 * cached shadow buffer, which is cheap; never the framebuffer) */
/* FABLE FE4 BEGIN F-5 masked reflection */
#if GUIREV2_FE4
/* The floor mirror of a rounded card: draw_reflection's picture, limited to the card's own shape. Mirror row i shows
   the card's row i from its bottom, so its span is that row's span of the radius-r card: the outside of the rounded
   corners (background, focus halo) is not mirrored, and the boundary pixel is blended by coverage. */
static void fe4_reflection(fb_t *fb, int x, int w, int y_bottom, int rows, int alpha0, int r) {
    if (rows <= 0 || alpha0 <= 0 || w <= 0) return;
    if (r > w / 2) r = w / 2;
    for (int i = 0; i < rows; i++) {
        int sy = y_bottom - 1 - i, dy = y_bottom + 6 + i;
        if (sy < 0 || sy >= fb->h || dy < 0 || dy >= fb->h) continue;
        uint32_t a = (uint32_t)alpha0 * (uint32_t)(rows - i) / (uint32_t)rows;
        int e = i < r ? rr_edge256(r, r - i) : 0, in = (e + 255) >> 8, f = e & 255;
        int x0 = x + in, x1 = x + w - in;
        const uint32_t *src = fb->pixels + (ptrdiff_t)sy * fb->pitch;
        uint32_t *dst = fb->pixels + (ptrdiff_t)dy * fb->pitch;
        if (f) {
            int lx = x0 - 1, rx = x1; uint8_t ea = (uint8_t)(a * (uint32_t)(255 - f) / 255u);
            if (lx >= 0 && lx < fb->w) blend_px(&dst[lx], argb_with_alpha(src[lx], ea));
            if (rx > lx && rx >= 0 && rx < fb->w) blend_px(&dst[rx], argb_with_alpha(src[rx], ea));
        }
        if (x0 < 0) x0 = 0;
        if (x1 > fb->w) x1 = fb->w;
        for (int px = x0; px < x1; px++) blend_px(&dst[px], argb_with_alpha(src[px], (uint8_t)a));
    }
}
#endif
/* FABLE FE4 END */
static void draw_reflection(fb_t *fb, int x, int w, int y_bottom, int rows, int alpha0) {
    if (rows <= 0 || alpha0 <= 0) return;
    int x0 = x < 0 ? 0 : x, x1 = x + w > fb->w ? fb->w : x + w;
    if (x0 >= x1) return;
    for (int i = 0; i < rows; i++) {
        int sy = y_bottom - 1 - i, dy = y_bottom + 6 + i;
        if (sy < 0 || sy >= fb->h || dy < 0 || dy >= fb->h) continue;
        uint32_t a = (uint32_t)alpha0 * (uint32_t)(rows - i) / (uint32_t)rows;
        const uint32_t *src = fb->pixels + (ptrdiff_t)sy * fb->pitch;
        uint32_t *dst = fb->pixels + (ptrdiff_t)dy * fb->pitch;
        for (int px = x0; px < x1; px++) blend_px(&dst[px], argb_with_alpha(src[px], (uint8_t)a));
    }
}
/* ---- perspective case (flow3d) ------------------------------------------- */
/* d_q8: signed distance from the focus in case units (Q8), continuous during the flow */
static void flow_layout(int32_t d_q8, int cscale_q8, int W, int H, int H_ref, int thick, case_geom_t *g) {
    int32_t ad = d_q8 < 0 ? -d_q8 : d_q8; int sign = d_q8 < 0 ? -1 : 1;
    int32_t a1 = ad > 256 ? 256 : ad, a2 = ad > 256 ? ad - 256 : 0;
    /* framing shelf: every case turns its front toward the selected one
     * (outer edge nearer), mirrored left/right; the selected case is frontal */
    /* centre -18 deg (right spine visible); the right side continues to -50, the left side swings through frontal to +45 */
    int32_t theta = -FLOW_YAW_C * 256 + (sign < 0 ? (((FLOW_YAW_L + FLOW_YAW_C) * 256 * a1) >> 8) : -(((FLOW_YAW_R - FLOW_YAW_C) * 256 * a1) >> 8));
    int32_t z0 = 256 * 1000 + ((200 * 256 * a1) >> 8) + ((58 * 256 * a2) >> 8);  /* recede with distance (gentler: more cases stay readable) */
    int32_t g0 = sign < 0 ? FLOW_G0 : FLOW_G0R, g1 = sign < 0 ? FLOW_G1 : FLOW_G1R;
    int32_t x = FLOW_CX + sign * (((g0 * a1) >> 8) + ((g1 * a2) >> 8) - (int32_t)(((s64)5 * a2 * (a2 - 256)) >> 16));   /* spacing tightens with depth (perspective) */
    /* every case stands on the same world floor: a shorter case (different
     * art height) is centred higher by half the difference, projected at its depth */
    int32_t yc = FLOW_YC - (int32_t)(((s64)(H - H_ref) * cscale_q8 / 256 * FLOW_F * 256) / (2 * (s64)z0));
    flow3d_geom(g, x, yc, (W * cscale_q8) >> 8, (H * cscale_q8) >> 8, (thick * cscale_q8) >> 8, theta, z0, FLOW_F, FLOW_CAM_X, FLOW_PERSP);
}
/* ---- constructed retail spines (REV3.12g) ---------------------------------
 * Built from the catalogue title, the consumer's name and the cover's dominant
 * colour in a per-system packaging profile; cached per visible case in direct
 * memory; never presented as scanned artwork. */
#define SPINE_SLOTS 14
#define SPINE_MAX_W 48
#define SPINE_MAX_H 480
typedef struct { int sys; u64 key; uint32_t tint; int w, h; uint32_t frame; uint32_t *px; int fold; } spine_slot_t;   /* fold: side the texture is currently oriented for */
static spine_slot_t g_spine[SPINE_SLOTS]; static uint32_t *g_spine_strip; static int g_spine_ok;
/* REV3.12j: the spine is the case's own material (the cover's edge colour, continued row by row); band_rgb
 * and cap_rgb are no longer painted -- text colours follow the material's luminance. Fields: band (unused),
 * band text (unused), wordmark length %, paper, paper mix, wordmark, code, kind (0 plastic / 1 cardboard), cap %, cap (unused), cap text (unused) */
static const spine_profile_t g_spine_prof[7] = {
    { 0x2B2158u, 0xE8E4FFu, 38, 0xF2F0EAu, 72, "GAME BOY ADVANCE", "GBA",  0, 13, 0xECEAF4u, 0x2B2158u },   /* plastic case: light cap with the code, indigo band with the condensed full wordmark */
    { 0xD8D8E0u, 0x2A2A3Au, 44, 0x26262Eu, 150, "SUPER NINTENDO", "SNES", 1,  0, 0x2A2A3Au, 0xE8E8F0u },   /* cardboard box: charcoal print, light grey band with the condensed wordmark, no cap (board box) */
    { 0x0E0E12u, 0xF0F0F0u, 26, 0xE8E8EAu, 60, "PLAYSTATION", "PS1",      0, 13, 0xD0D0D8u, 0x0E0E12u },
    { 0x1A2A66u, 0xE6ECFFu, 26, 0xE6EAF4u, 60, "PLAYSTATION 2", "PS2",    0, 13, 0xE6ECFFu, 0x1A2A66u },
    { 0xF2F2F4u, 0xE86A10u, 24, 0xF4F4F6u, 70, "SEGA DREAMCAST", "DC",    0, 13, 0xE86A10u, 0xFFFFFFu },
    { 0x4A3E8Cu, 0xECE8FFu, 28, 0xECEAF4u, 66, "NINTENDO GAMECUBE", "GC", 0, 13, 0xECE8FFu, 0x4A3E8Cu },
    { 0x283054u, 0xC0C8E8u, 28, 0xE0E4F0u, 60, "SYSTEM", "SYS",           0,  0, 0x283054u, 0xC0C8E8u },
};
static int spine_tf(fb_t *fb, int x, int y, const char *s, u32 c, void *ctx) { (void)ctx; return g_font[TK_SMALL] ? asset_text(fb, g_font[TK_SMALL], x, y, s, c) : 0; }
static int spine_wf(const char *s, void *ctx) { (void)ctx; return g_font[TK_SMALL] ? asset_text_w(g_font[TK_SMALL], s) : 1 << 20; }
static int spine_tf_ui(fb_t *fb, int x, int y, const char *s, u32 c, void *ctx) { (void)ctx; return g_font[TK_UI] ? asset_text(fb, g_font[TK_UI], x, y, s, c) : 0; }
static int spine_wf_ui(const char *s, void *ctx) { (void)ctx; return g_font[TK_UI] ? asset_text_w(g_font[TK_UI], s) : 1 << 20; }
static spine_font_t g_sf_small, g_sf_ui;    /* band/cap face (small) and the title face (UI, 26 px) for thick media */
static void spine_init(void) {
    g_sf_small.tf = spine_tf; g_sf_small.wf = spine_wf; g_sf_small.line_h = ui_line_h(TK_SMALL); g_sf_small.ctx = 0;
    g_sf_ui.tf = spine_tf_ui; g_sf_ui.wf = spine_wf_ui; g_sf_ui.line_h = g_font[TK_UI] ? ui_line_h(TK_UI) : 0; g_sf_ui.ctx = 0;
    g_spine_strip = (uint32_t *)dmem_alloc((u64)SPINE_MAX_W * SPINE_MAX_H * 4);
    for (int i = 0; i < SPINE_SLOTS; i++) { g_spine[i].px = (uint32_t *)dmem_alloc((u64)SPINE_MAX_W * SPINE_MAX_H * 4); g_spine[i].key = 0; g_spine[i].sys = -1; g_spine[i].frame = 0; }
    g_spine_ok = g_spine_strip && g_spine[SPINE_SLOTS - 1].px && g_font[TK_SMALL];
    printf("SPINE: constructed retail spines %s (%d slots x %d KB direct memory, %d system profiles: continuous cover material, upright code, condensed bold wordmark, printed title, plastic gloss / board texture; all rings share a 2-bake frame budget requested nearest first, side flips mirrored in place; title face %s; built from catalogue title + cover, not scanned art)\n",
           g_spine_ok ? "ready" : "DISABLED (no direct memory or small font) -> flat spines", SPINE_SLOTS, SPINE_MAX_W * SPINE_MAX_H * 4 / 1024, N_CONSUMERS, g_sf_ui.line_h ? "UI 26 px on 40-px media" : "small only");
}
static uint32_t g_spine_bake_frame, g_spine_bakes;
static uint32_t g_dcov_standin_frame, g_dcov_standins_frame;                   /* per-frame budget (shared with the far-ring spine bakes) */
static uint32_t g_spine_bakes_total, g_spine_bake_max, g_spine_capped;          /* spine bake statistics (REV3.12l) */
static uint32_t g_spine_bakes_near, g_spine_bakes_far, g_spine_remirror;        /* REV3.12n: near/far split, side flips served by mirroring */
static const asset_img_t *spine_get(int sys, const game_entry_t *g, const game_art_t *a, int w, int h, uint32_t tint, const asset_img_t *cover, int fold_right, int ring, asset_img_t *out) {
    tint = (tint & 0x00FFFFFFu) | (cover ? 0x02000000u : 0);                   /* cover presence is part of the key; the SIDE is not (REV3.12n): a side change mirrors the texture in place */
    if (!g_spine_ok || w < 8 || h < 32) return 0;
    if (w > SPINE_MAX_W) w = SPINE_MAX_W;
    if (h > SPINE_MAX_H) h = SPINE_MAX_H;
    u64 key = a ? a->key : 0;
    if (!key) { const char *p = g->name; u64 hsh = 1469598103934665603ull; while (*p) { hsh ^= (u8)*p++; hsh *= 1099511628211ull; } key = hsh | 1; }
    int lru = 0;
    for (int i = 0; i < SPINE_SLOTS; i++) {
        spine_slot_t *sl = &g_spine[i];
        if (sl->sys == sys && sl->key == key && sl->tint == tint && sl->w == w && sl->h == h) {
            sl->frame = g_frame;
            if (sl->fold != (fold_right & 1)) {                                     /* the case crossed the centre: mirror the columns (13k px) instead of rebaking */
                for (int yy = 0; yy < h; yy++) { uint32_t *r = sl->px + (ptrdiff_t)yy * w; for (int x = 0; x < w / 2; x++) { uint32_t t = r[x]; r[x] = r[w - 1 - x]; r[w - 1 - x] = t; } }
                sl->fold = fold_right & 1; g_spine_remirror++;
            }
            out->w = (u32)w; out->h = (u32)h; out->px = sl->px; return out;
        }
        if (sl->frame < g_spine[lru].frame) lru = i;
    }
    if (g_spine_bake_frame != g_frame) { g_spine_bake_frame = g_frame; g_spine_bakes = 0; }
    {   /* REV3.12l: far rings share the frame's bake budget with the default-box stand-ins (2 units): never both on one frame */
        int allow = 2 - (int)(g_dcov_standin_frame == g_frame ? g_dcov_standins_frame : 0); if (allow < 0) allow = 0;
        if ((int)g_spine_bakes >= allow) { g_spine_capped++; return 0; }        /* REV3.12n: EVERY ring shares the 2-unit frame budget (requests arrive nearest first) */
    }
    g_spine_bakes++; g_spine_bakes_total++; if (g_spine_bakes > g_spine_bake_max) g_spine_bake_max = g_spine_bakes;
    if (ring < 2) g_spine_bakes_near++; else g_spine_bakes_far++;
    spine_slot_t *sl = &g_spine[lru]; char title[80]; game_title(g, a, title, sizeof title);
    spine_bake(sl->px, w, h, &g_spine_prof[sys >= 0 && sys < 7 ? sys : 6], title, tint & 0x00FFFFFFu, cover, fold_right, &g_sf_small, w >= 38 && g_sf_ui.line_h ? &g_sf_ui : &g_sf_small, g_spine_strip);
    sl->sys = sys; sl->key = key; sl->tint = tint; sl->w = w; sl->h = h; sl->frame = g_frame; sl->fold = fold_right & 1;
    out->w = (u32)w; out->h = (u32)h; out->px = sl->px; return out;
}

/* ---- default retail boxes for games without artwork (REV3.12i) -------------
 * Constructed per system (paper tint from the game's accent, platform band with
 * the wordmark, printed frame) with the title and code printed on top; baked
 * once per game into direct memory (<= 3 bakes per frame), then drawn through
 * the normal cover path so it gets gloss, reflections and a wrapped spine. */
#define DCOV_SLOTS 12                                                           /* REV3.12l: >= 9 visible + 2 prefetched + slack (was 8: thrashed on the SNES page) */
#define DCOV_INFLIGHT 2                                                         /* bake buffers the loader thread may be filling */
#define DCOV_MAX_PX (280 * 400)                                                 /* REV3.12r3: the largest front in g_consumers (PS2/GC 280x400); GBA 330x330 = 108,900, SNES 380x270 = 102,600 fit; a larger front is refused by the existing guards (stand-in) */
typedef struct {
    int sys; u64 key; uint32_t accent; int w, h; uint32_t frame; uint32_t *px;
    int full;                              /* 1 = the full printed front; 0 = the cheap stand-in (same layout, no glow/grain) */
    int inflight, pending;                 /* a bake is running for this slot / waits for a free bake buffer            */
    char title[96]; const char *code; const cover_profile_t *prof;
} dcov_slot_t;
typedef struct { volatile int state; int slot; uint32_t *buf; } dcov_req_t;    /* state: 0 free, 1 queued, 2 baking (loader thread), 3 done */
static dcov_slot_t g_dcov[DCOV_SLOTS]; static dcov_req_t g_dcov_req[DCOV_INFLIGHT]; static uint32_t *g_dcov_strip; static int g_dcov_ok;
static uint32_t g_dcov_hits, g_dcov_misses, g_dcov_standins, g_dcov_standin_max, g_dcov_async_done, g_dcov_noslot, g_dcov_prefetches, g_dcov_prefetch_frame, g_dcov_jobs_posted;
static const cover_profile_t g_cover_prof[7] = {
    { 0x2E3358u, 90, 0xC9CCD5u, 0x1C1F30u, 1, 17, "GAME BOY ADVANCE", "GBA" },   /* REV3.12p: metallic silver band, embossed dark lettering */   /* REV3.12j: dark slate field tinted by the game, silver band, dark lettering (reference) */
    { 0x111116u, 0, 0x0E0E12u, 0xD8202Cu, 0, 22, "SUPER NINTENDO", "SNES" },   /* REV3.12p: black box, black header with red wordmark, red accent rule, silver-framed grey field */   /* REV3.12m final: black/grey printed box, strong grey header, grey title field */
    { 0x1A1A24u, 60, 0x0E0E12u, 0xF0F0F0u, 0, 16, "PLAYSTATION", "PS1" },
    { 0x202A58u, 60, 0x1A2A66u, 0xE6ECFFu, 1, 14, "PLAYSTATION 2", "PS2" },
    { 0xEAEAF0u, 25, 0xF2F2F4u, 0xE86A10u, 0, 18, "SEGA DREAMCAST", "DC" },
    { 0x2A2452u, 70, 0x4A3E8Cu, 0xECE8FFu, 1, 14, "NINTENDO GAMECUBE", "GC" },
    { 0x1A2040u, 40, 0x283054u, 0xC0C8E8u, 0, 18, "SYSTEM", "SYS" },
};
static void dcov_init(void) {
    g_dcov_strip = (uint32_t *)dmem_alloc(480u * 64u * 4u);
    for (int i = 0; i < DCOV_SLOTS; i++) { g_dcov[i].px = (uint32_t *)dmem_alloc((u64)DCOV_MAX_PX * 4); g_dcov[i].sys = -1; g_dcov[i].frame = 0; g_dcov[i].full = 0; g_dcov[i].inflight = 0; g_dcov[i].pending = 0; }
    for (int i = 0; i < DCOV_INFLIGHT; i++) { g_dcov_req[i].buf = (uint32_t *)dmem_alloc((u64)DCOV_MAX_PX * 4); g_dcov_req[i].state = 0; g_dcov_req[i].slot = -1; }
    for (int i = 0; i < N_CONSUMERS; i++) if (g_consumers[i].front_w * g_consumers[i].front_h > DCOV_MAX_PX) printf("DCOV: WARNING %s front %dx%d exceeds the slot (%d px) -> stand-ins only\n", g_consumers[i].name, g_consumers[i].front_w, g_consumers[i].front_h, DCOV_MAX_PX);   /* REV3.12r3 */
    g_dcov_ok = g_dcov_strip && g_dcov[DCOV_SLOTS - 1].px && g_dcov_req[DCOV_INFLIGHT - 1].buf && g_font[TK_UI] && g_font[TK_SMALL];
    printf("DCOV: default retail boxes %s (%d slots + %d bake buffers x %d KB = %u KB direct memory; stand-in on the render thread, full front on the loader thread, ring-5 prefetch; constructed from system profile + title, not scanned art)\n",
           g_dcov_ok ? "ready" : "DISABLED -> striped placeholders", DCOV_SLOTS, DCOV_INFLIGHT, DCOV_MAX_PX * 4 / 1024, (unsigned)((DCOV_SLOTS + DCOV_INFLIGHT) * (DCOV_MAX_PX * 4 / 1024) + 480 * 64 * 4 / 1024));
}
/* title, printed rule and code badge: on the stand-in (render thread) and on the full front (loader thread); pure on its buffer */
static void dcov_print(uint32_t *px, int w, int h, const cover_profile_t *p, uint32_t accent, const char *title, const char *code) {
    fb_t tfb; tfb.pixels = px; tfb.pitch = w; tfb.w = w; tfb.h = h;
    (void)accent;
    uint32_t ink = 0xFF1E2030u, soft = 0xFF5A5E70u, badge_ink = 0xFFE8EAF2u;      /* REV3.12m: dark bold title on the grey field, light badge on the dark strip */
    int bw = (p->band_vertical ? w : h) * p->band_pct / 100, strip_y = h - h * 12 / 100;
    int fx0 = (p->band_vertical ? bw : 0) + 12, fy0 = (p->band_vertical ? 0 : bw) + 12, fx1 = w - 12, fy1 = strip_y - 8;   /* == spine_default_cover's grey field */
    int tx = fx0 + 20, tw = fx1 - fx0 - 40;
    int face = (g_font[TK_TILE] && ui_text_w(TK_TILE, title) <= tw * 5 / 2) ? TK_TILE : TK_UI;      /* bold packaging title when it fits in ~2.5 lines */
    int lh = ui_line_h(face) + 2, nlines = ui_text_w(face, title) <= tw ? 1 : ui_text_w(face, title) <= tw * 2 ? 2 : 3;
    int ty = fy0 + ((fy1 - fy0) - nlines * lh) * 42 / 100; if (ty < fy0 + 14) ty = fy0 + 14;   /* a little above centre, like a printed title block */
    int lines = ui_text_wrapped(&tfb, face, tx, ty, tw, title, ink, 3);
    gui_draw_panel(&tfb, tx, ty + lines * lh + 10, tw / 2, 2, 1, soft, 0);          /* printed rule under the title */
    int cw = ui_text_w(TK_SMALL, code) + 18;
    draw_ring_panel(&tfb, w - cw - 18, strip_y + (h - strip_y - 26) / 2, cw, 26, 13, argb_with_alpha(badge_ink, 0x28), argb_with_alpha(badge_ink, 0x90), 1);
    ui_text(&tfb, TK_SMALL, w - cw - 9, strip_y + (h - strip_y - 26) / 2 + 2, code, badge_ink);
}
/* stand-in front (render thread, ~110k opaque stores, no per-pixel math): the same band, field gradient, bottom strip, frame
 * and edges as the full front, without the radial glow, gloss and grain -- so the later swap only adds light, never moves anything */
static void dcov_standin(uint32_t *px, int w, int h, const cover_profile_t *p, uint32_t accent) {
    uint32_t base = lerp_rgb_q8(p->base_rgb & 0xFFFFFFu, accent & 0xFFFFFFu, p->base_mix_q8);
    int bw = (p->band_vertical ? w : h) * p->band_pct / 100, strip_y = h - h * 12 / 100;
    int fy0 = p->band_vertical ? 0 : bw, fh = h - fy0 > 0 ? h - fy0 : 1;
    uint32_t btop = lerp_rgb_q8(p->band_rgb & 0xFFFFFFu, 0xFFFFFFu, 14), bbot = lerp_rgb_q8(p->band_rgb & 0xFFFFFFu, 0x000000u, 18);
    int fx0 = (p->band_vertical ? bw : 0) + 12, ffy0 = fy0 + 12, fx1 = w - 12, fy1 = strip_y - 8, ffh = fy1 - ffy0 > 0 ? fy1 - ffy0 : 1;   /* == the grey field */
    (void)fh;
    for (int y = 0; y < h; y++) {
        uint32_t bc = lerp_rgb_q8(lerp_rgb_q8(base, 0xFFFFFFu, 10), lerp_rgb_q8(base, 0x000000u, 24), y * 256 / (h > 1 ? h : 1));   /* border */
        if (y >= strip_y) bc = lerp_rgb_q8(bc, 0x000000u, 70);
        if (y == strip_y) bc = lerp_rgb_q8(bc, 0xFFFFFFu, 22);
        uint32_t fc = lerp_rgb_q8(0xB4B8C2u, 0x8E929Cu, y < ffy0 ? 0 : y >= fy1 ? 256 : (y - ffy0) * 256 / ffh);                    /* grey field (REV3.12p: a step darker) */
        uint32_t brow = p->band_vertical ? 0 : lerp_rgb_q8(btop, bbot, y * 256 / (bw > 1 ? bw : 1));
        uint32_t *row = px + (ptrdiff_t)y * w;
        for (int x = 0; x < w; x++) {
            int in_band = p->band_vertical ? x < bw : y < bw; uint32_t c;
            if (in_band) c = p->band_vertical ? lerp_rgb_q8(btop, bbot, x * 256 / (bw > 1 ? bw : 1)) : brow;
            else if (x >= fx0 && x < fx1 && y >= ffy0 && y < fy1) { c = fc; if (x == fx0 || x == fx1 - 1 || y == ffy0 || y == fy1 - 1) c = lerp_rgb_q8(c, 0x000000u, 34); }
            else c = bc;
            int e = p->band_vertical ? x - bw : y - bw;
            if (e == 0 || e == 1) c = lerp_rgb_q8(c, 0x000000u, 44); else if (e == 2) c = lerp_rgb_q8(c, 0xFFFFFFu, 18);
            if (x < 2 || y < 2 || x >= w - 2 || y >= h - 2) c = lerp_rgb_q8(c, 0x000000u, 46);
            row[x] = 0xFF000000u | c;
        }
    }
}
/* loader-thread job: bakes every queued request into ITS OWN buffer (never a slot buffer the render thread reads),
 * touching only read-only fonts/profiles and the shared bake scratch, which no other thread uses. */
static void dcov_job(void *arg) {
    (void)arg;
    for (int r = 0; r < DCOV_INFLIGHT; r++) {
        dcov_req_t *rq = &g_dcov_req[r];
        if (__atomic_load_n(&rq->state, __ATOMIC_ACQUIRE) != 1) continue;
        __atomic_store_n(&rq->state, 2, __ATOMIC_RELEASE);
        dcov_slot_t *sl = &g_dcov[rq->slot];
        spine_default_cover(rq->buf, sl->w, sl->h, sl->prof, sl->accent, spine_tf, spine_wf, ui_line_h(TK_SMALL), 0, g_dcov_strip);
        dcov_print(rq->buf, sl->w, sl->h, sl->prof, sl->accent, sl->title, sl->code);
        __atomic_store_n(&rq->state, 3, __ATOMIC_RELEASE);
    }
}
static void dcov_enqueue_pending(void) {
    for (int i = 0; i < DCOV_SLOTS; i++) {
        dcov_slot_t *sl = &g_dcov[i]; if (!sl->pending || sl->inflight) continue;
        for (int r = 0; r < DCOV_INFLIGHT; r++) {
            dcov_req_t *rq = &g_dcov_req[r]; if (__atomic_load_n(&rq->state, __ATOMIC_ACQUIRE) != 0) continue;
            rq->slot = i; sl->inflight = 1; sl->pending = 0; __atomic_store_n(&rq->state, 1, __ATOMIC_RELEASE); break;
        }
    }
}
/* once per frame on the render thread: publish finished bakes (pointer swap between frames -> no tearing, no popping of
 * geometry: the stand-in already has the layout), enqueue waiting slots, post the job when the loader's job slot is free */
static void dcov_tick(void) {
    if (!g_dcov_ok) return;
    if (g_dcov_standin_frame != g_frame) { g_dcov_standin_frame = g_frame; g_dcov_standins_frame = 0; }
    for (int r = 0; r < DCOV_INFLIGHT; r++) {
        dcov_req_t *rq = &g_dcov_req[r];
        if (__atomic_load_n(&rq->state, __ATOMIC_ACQUIRE) != 3) continue;
        dcov_slot_t *sl = &g_dcov[rq->slot]; uint32_t *t = sl->px; sl->px = rq->buf; rq->buf = t;
        sl->full = 1; sl->inflight = 0; rq->slot = -1; g_dcov_async_done++;
        __atomic_store_n(&rq->state, 0, __ATOMIC_RELEASE);
    }
    dcov_enqueue_pending();
    int queued = 0; for (int r = 0; r < DCOV_INFLIGHT; r++) if (__atomic_load_n(&g_dcov_req[r].state, __ATOMIC_ACQUIRE) == 1) queued = 1;
    if (queued && artc_job_done()) { if (artc_post_job(dcov_job, 0)) g_dcov_jobs_posted++; }   /* never while the page-plate job is pending */
}
static int dcov_find(int sys, u64 key, uint32_t accent, int w, int h, int *lru_out) {
    int lru = -1;
    for (int i = 0; i < DCOV_SLOTS; i++) {
        dcov_slot_t *sl = &g_dcov[i];
        if (sl->sys == sys && sl->key == key && sl->accent == accent && sl->w == w && sl->h == h) return i;
        if (!sl->inflight && (lru < 0 || sl->frame < g_dcov[lru].frame)) lru = i;   /* never evict a slot being baked */
    }
    *lru_out = lru; return -1;
}
static u64 dcov_key(const game_entry_t *g, const game_art_t *a) {
    u64 key = a && a->key ? a->key : 0;
    if (!key) { const char *p = g->name; u64 hsh = 1469598103934665603ull; while (*p) { hsh ^= (u8)*p++; hsh *= 1099511628211ull; } key = hsh | 1; }
    return key;
}
static int dcov_make(int sys, const game_entry_t *g, const game_art_t *a, const consumer_row *cr, int lru, u64 key) {
    dcov_slot_t *sl = &g_dcov[lru]; const cover_profile_t *p = &g_cover_prof[sys >= 0 && sys < 7 ? sys : 6];
    sl->sys = sys; sl->key = key; sl->accent = g->accent & 0x00FFFFFFu; sl->w = cr->front_w; sl->h = cr->front_h; sl->frame = g_frame;
    sl->full = 0; sl->inflight = 0; sl->pending = 1; sl->code = cr->code; sl->prof = p;
    game_title(g, a, sl->title, sizeof sl->title);
    dcov_standin(sl->px, sl->w, sl->h, p, sl->accent);
    dcov_print(sl->px, sl->w, sl->h, p, sl->accent, sl->title, sl->code);
    dcov_enqueue_pending();
    return lru;
}
static const asset_img_t *dcov_get(int sys, const game_entry_t *g, const game_art_t *a, const consumer_row *cr, asset_img_t *out) {
    if (!g_dcov_ok) return 0;
    int w = cr->front_w, h = cr->front_h; if (w * h > DCOV_MAX_PX) return 0;
    u64 key = dcov_key(g, a); int lru;
    int i = dcov_find(sys, key, g->accent & 0x00FFFFFFu, w, h, &lru);
    if (i >= 0) { g_dcov[i].frame = g_frame; g_dcov_hits++; out->w = (u32)w; out->h = (u32)h; out->px = g_dcov[i].px; return out; }
    g_dcov_misses++;
    if (lru < 0) { g_dcov_noslot++; return 0; }                                 /* every slot is being baked (cannot happen with 2 buffers and 12 slots) */
    if (g_dcov_standin_frame != g_frame) { g_dcov_standin_frame = g_frame; g_dcov_standins_frame = 0; }
    if (g_dcov_standins_frame >= 2) { g_dcov_noslot++; return 0; }               /* budget: at most two stand-ins per frame (the striped placeholder for one frame) */
    g_dcov_standins_frame++; g_dcov_standins++; if (g_dcov_standins_frame > g_dcov_standin_max) g_dcov_standin_max = g_dcov_standins_frame;
    i = dcov_make(sys, g, a, cr, lru, key);
    out->w = (u32)w; out->h = (u32)h; out->px = g_dcov[i].px; return out;
}
/* ring-5 prefetch: the case about to enter the shelf gets its stand-in and queued bake now (one per frame) */
static void dcov_prefetch(int sys, const game_entry_t *g, const game_art_t *a, const consumer_row *cr) {
    if (!g_dcov_ok) return;
    int w = cr->front_w, h = cr->front_h; if (w * h > DCOV_MAX_PX) return;
    u64 key = dcov_key(g, a); int lru;
    int i = dcov_find(sys, key, g->accent & 0x00FFFFFFu, w, h, &lru);
    if (i >= 0) { g_dcov[i].frame = g_frame; return; }                           /* protected from eviction while it is next in line */
    if (lru < 0 || g_dcov_prefetch_frame == g_frame) return;                      /* one prefetch bake per frame */
    if (g_dcov_standin_frame != g_frame) { g_dcov_standin_frame = g_frame; g_dcov_standins_frame = 0; }
    if (g_dcov_standins_frame >= 2) return;
    g_dcov_prefetch_frame = g_frame; g_dcov_standins_frame++; g_dcov_prefetches++;
    dcov_make(sys, g, a, cr, lru, key);
}

static void draw_case3d(fb_t *fb, int32_t d_q8, int cscale_q8, const game_entry_t *g, const game_art_t *a,
                        const asset_img_t *bx, int bx_alpha, const consumer_row *cr, int is_center, int pa, int fav, uint32_t wobble, int sys)
{
    asset_img_t dimg;
    if (!bx) { bx = dcov_get(sys, g, a, cr, &dimg); if (bx) bx_alpha = 256; }   /* no artwork: a constructed default retail box */
    int W = bx ? (int)bx->w : cr->front_w, H = bx ? (int)bx->h : cr->front_h;
    int32_t adq = d_q8 < 0 ? -d_q8 : d_q8;
    case_geom_t cg; flow_layout(d_q8, cscale_q8, W, H, cr->front_h, cr->thick, &cg);
    /* focus weight: 256 at the focus, fading over one slot, so the halo and the
     * material never step when the nearest case changes mid-scroll */
    int32_t near = adq >= 256 ? 0 : 256 - adq;
    int pulse = 184 + ((g_pulse_q14 + 16384) * 72 >> 15);                     /* 184..256 Q8, 2.6 s breathing */
    pulse += ((256 - pulse) * g_launch_glow_q8) >> 8;                          /* REV3.15g3a: the launch pop lifts the halo to the top of its own range (no effect while browsing) */
    uint32_t dom = bx ? artc_dominant(sys, a->key, ARTC_BX) : 0;
    uint32_t tint = dom ? dom : (cr->accent & 0x00FFFFFFu);
    uint32_t spine = lerp_rgb_q8(tint, 0x0A0C14u, 136);                          /* flat fallback = the dark side material (REV3.12o addendum), so a capped frame does not pop */            /* flat fallback when no texture */
    asset_img_t simg; const asset_img_t *sp = (cg.sx1 > cg.sx0 && !(is_center && adq <= 64)) ? spine_get(sys, g, a, cr->thick, H > SPINE_MAX_H ? SPINE_MAX_H : H, tint, bx, cg.sx0 < cg.x0, adq >> 8, &simg) : 0;   /* REV3.12n: the selected case shows the reflective edge, never a baked side */   /* fold toward the cover's near edge */
    flow3d_style_t st = adq > 3 * 256 + 128 ? g_st_far : bx ? (is_center ? g_st_sel : g_st_gloss) : g_st_ph;   /* far pair (ring 4): plain */
    if (is_center && !bx) { st.sweep_peak = 24; st.top_edge = 0x90; }
    st.refl_pct = adq < 128 ? FLOW_REFL_SEL : adq < 256 + 128 ? FLOW_REFL_R1 : adq < 2 * 256 + 128 ? FLOW_REFL_R2 : adq < 3 * 256 + 128 ? FLOW_REFL_R3 : 0;
    st.refl_alpha = adq < 128 ? 0xB0 : adq < 256 + 128 ? 0x78 : adq < 2 * 256 + 128 ? 0x60 : 0x48;   /* REV3.12n: strong under the selection, subdued outward */
    if (adq < 2 * 256 + 128 && (bx || is_center)) {                             /* ONE slow light crossing the shelf (11 s), broad and soft, strongest at the focus; phase is global */
        int32_t pos = (int32_t)((g_t_ms % 11000u) * 2400u / 11000u) - 400;
        st.sweep_q16 = pos << 16; st.sweep_w_q16 = 120 << 16; st.sweep_peak = (u8)(10 + ((16 * near) >> 8));
    }
    if (is_center && near > 0) {                                                /* bold feathered halo around the whole silhouette + light pooling beneath (REV3.12h: r 52, bright 10-px band) */
        uint32_t strength = (uint32_t)((near * pulse) >> 8);                    /* 0..256 */
        gui_draw_glow(fb, (cg.x0 + cg.x1) / 2, cg.yc + 24, 210, al(argb_with_alpha(GLOW_HALO, (uint8_t)((0x9C * strength) >> 8)), pa), 0);
        /* REV3.12q: the halo is drawn AFTER the case (below) so it blooms over the reflection and contact shadow instead of being cut by them */
    }
    int edge_t = 0;                                                             /* REV3.12k: 0..256 = how much the near edge is the plain reflective highlight */
    if (is_center && adq < 128) {
        edge_t = (128 - adq) * 2; if (edge_t > 256) edge_t = 256;
        spine = lerp_rgb_q8(spine, GLOW_CORE & 0x00FFFFFFu, edge_t);               /* printed side -> blue-white reflective edge, continuously */
        if (edge_t >= 128) { sp = 0; st.plain_spine = 1; }                          /* no printed spine, cap or band on the selected case's edge */
    }
    {   /* REV3.12n: page fades and shelf depth by DIMMING the material -- the opaque fast path always; never nine
         * alpha-blended cases (the REV3.12i2/m return hitch). Neighbours darken continuously with distance so the
         * selection dominates (256 at the focus -> 150 from ring 3 on; interpolated, so navigation never steps). */
        int dim = adq >= 3 * 256 ? 150 : 256 - (adq * 106) / (3 * 256);
        int pq = pa > 256 ? 256 : pa, dq = (dim * pq) >> 8;
        if (bx) dq = (dq * flow3d_fade_dim_q8(bx_alpha)) >> 8;                    /* C6R1: a cover arriving from the cache brightens in on the opaque path (256 when settled = unchanged) */
        cg.sh0 = (cg.sh0 * dq) >> 8; cg.sh1 = (cg.sh1 * dq) >> 8; cg.ssh0 = (cg.ssh0 * dq) >> 8; cg.ssh1 = (cg.ssh1 * dq) >> 8;
        st.top_edge = (u8)((st.top_edge * dq) >> 8); st.sweep_peak = (u8)((st.sweep_peak * pq) >> 8); st.contact = (u8)((st.contact * pq) >> 8);
        st.edge_scale = (u8)(dq > 255 ? 255 : dq);
    }
    flow3d_draw(fb, &cg, bx, lerp_rgb_q8(0x1A2450u, g->accent & 0x00FFFFFFu, 150), spine, sp,
                255, &st, wobble, 0);                                            /* C6R1: never the alpha-blended path (was the cover's fade-in alpha) */
    if (is_center && near > 0) {                                                /* REV3.12q: halo after the case -- only pixels outside the silhouette are touched, so it now blooms over the floor reflection too */
        u64 th0 = plat_time_us();                                               /* REV3.12r: halo + orbit time -> PERF halo= */
        uint32_t strength = (uint32_t)((near * pulse) >> 8);
        flow3d_halo_orbit((uint32_t)((g_t_ms % 10000u) * 256u / 10000u), (uint32_t)(0xD0 * strength >> 8));   /* one clockwise circuit per 10 s (REV3.12q), brighter head + soft trail */
        flow3d_halo(fb, &cg, FLOW_HALO_R, GLOW_CORE, GLOW_HALO, (strength * (uint32_t)(pa > 256 ? 256 : pa)) >> 8);
        flow3d_halo_orbit(0, 0);
        g_halo_us += plat_time_us() - th0;
    }
    if (edge_t > 0 && cg.sx1 > cg.sx0) {                                          /* soft reflective strip outside the edge, breathing with the halo */
        int ex0 = cg.sx1 > cg.x1 ? cg.sx1 : cg.x1, top = cg.yc - cg.h0 / 2, bot = cg.yc + cg.h0 / 2;
        uint32_t a0 = (uint32_t)(0xA8 * edge_t >> 8) * (uint32_t)pulse >> 8;
        for (int k = 0; k < 4; k++) {
            int x = ex0 + k; if (x < 0 || x >= fb->w) continue;
            uint32_t a = a0 * (uint32_t)(4 - k) / 4u;
            for (int y = top < 0 ? 0 : top; y < (bot > fb->h ? fb->h : bot); y++) {
                int e = y - top < bot - y ? y - top : bot - y; uint32_t ae = e >= 24 ? a : a * (uint32_t)(e + 1) / 25u;   /* eased ends */
                blend_px(&fb->pixels[(ptrdiff_t)y * fb->pitch + x], al(argb_with_alpha(GLOW_CORE, (uint8_t)ae), pa));
            }
        }
    }
    if (!bx && is_center) {                                                     /* printed label: title on the band, system code on the header */
        char nm[96]; game_title(g, a, nm, sizeof nm);
        int fw = cg.x1 - cg.x0, top = cg.yc - cg.h0 / 2;
        int band_y = top + (cg.h0 * 150) / 256, band_h = (cg.h0 * 72) / 256;
        ui_text_wrapped(fb, TK_UI, cg.x0 + 22, band_y + (band_h - 2 * (ui_line_h(TK_UI) + 2)) / 2 + 2, fw - 44, nm, al(0xFF14183Cu, pa), 2);
        int cw = ui_text_w(TK_SMALL, cr->code) + 16;
        gui_draw_panel(fb, cg.x0 + 16, top + 8, cw, 24, 12, al(0xA0080C20u, pa), 0);
        ui_text(fb, TK_SMALL, cg.x0 + 24, top + 10, cr->code, al(C_TEXT, pa));
        const char *tag = (a && a->cat) ? "" : "NO DATABASE MATCH";
        if (tag[0]) ui_text(fb, TK_SMALL, cg.x0 + 22, top + cg.h0 - 34, tag, al(argb_with_alpha(C_TEXT, 0x80), pa));
    }
    if (fav) { int fx = cg.x1 - 22, fy = cg.yc - (is_center ? cg.h0 : (cg.h0 < cg.h1 ? cg.h1 : cg.h0)) / 2 + 22; draw_disc(fb, fx, fy, 12, al(C_AMBER, pa)); ui_text(fb, TK_SMALL, fx - 5, fy - 12, "*", al(0xFF201000u, pa)); }
}

/* ---- right column: information / actions (Image 3) ----------------------- */
static void draw_info_panel2(fb_t *fb, int x, int y, int w, int h, const game_entry_t *g, const game_art_t *a,
                             const asset_img_t *im, int im_alpha,
                             const consumer_row *cr, int n_games, int n_found, int idx, int act_focus, int fav, int pa)
{
    if (!g_page_baked) {
        draw_ring_panel(fb, x, y, w, h, 22, al(C_PANEL_HI, pa), al(C_EDGE, pa), 1);
        gui_draw_glow(fb, x + w - 60, y + 40, 110, al(argb_with_alpha(cr->accent, 0x40), pa), 0);
    }
    int yy = y + 26;
/* N64FE UI BEGIN details panel: graphics row state */
#if GUIREV2_N64_FRONTEND
    unsigned gfx_sys = (unsigned)(cr - g_consumers); uint64_t gfx_key = a ? a->key : 0;
    int gfx_n = a ? fe_gfxui_count(gfx_sys) : 0, gfx_focus = -1;
    if (gfx_n && act_focus == ACT_PLAY && g_gfxui.focus >= 0) { gfx_focus = g_gfxui.focus; act_focus = -1; }   /* the chip has the focus, not Play */
#endif
/* N64FE UI END */
    int iw = w - 64, ih = 180;
    if (im || (a && a->cat && (a->cat->flags & 3))) {           /* reserve the strip while the image streams in */
        gui_draw_panel(fb, x + 32, yy, iw, ih, 12, al(0xC0080C20u, pa), 0);
        if (im) {
            int dw = (int)im->w, dh = (int)im->h;
            if (dw > iw) { dh = dh * iw / dw; dw = iw; }
            if (dh > ih) { dw = dw * ih / dh; dh = ih; }
            int a8 = (pa * im_alpha) >> 8; if (a8 > 255) a8 = 255;
            if (dw == (int)im->w && dh == (int)im->h) asset_blit(fb, im, x + 32 + (iw - dw) / 2, yy + (ih - dh) / 2, dw, dh, (u8)a8);
            else asset_blit_nn(fb, im, x + 32 + (iw - dw) / 2, yy + (ih - dh) / 2, dw, dh, (u8)a8);
        }
        yy += ih + 14;
    }
    char nm[96]; game_title(g, a, nm, sizeof nm);
    int lines = ui_text_wrapped(fb, TK_TILE, x + 32, yy, w - 64, nm, al(C_TEXT, pa), 2);
    yy += lines * (ui_line_h(TK_TILE) + 2) + 6;
    int px = x + 32;
    if (a && a->cat && a->cat->year[0])  px = pill(fb, px, yy, a->cat->year, C_TEXT_SOFT, pa);
    if (a && a->cat && a->cat->genre[0]) px = pill(fb, px, yy, a->cat->genre, C_TEXT_SOFT, pa);
    px = pill(fb, px, yy, cr->code, cr->accent, pa);
    if (a && a->cat && a->cat->region[0] && px < x + w - 120) px = pill(fb, px, yy, a->cat->region, C_TEXT_SOFT, pa);
    if (fav && px < x + w - 120) px = pill(fb, px, yy, "FAVORITE", C_AMBER, pa);
    yy += 36;
    gui_draw_panel(fb, x + 32, yy, w - 64, 1, 1, al(0x40506AB0u, pa), 0); yy += 12;
    char sz[24]; fmt_size(sz, g->size);
    const char *rows[8][2]; int nr = 0;
/* N64FE UI BEGIN details panel: GRAPHICS takes the SYSTEM line */
#if GUIREV2_N64_FRONTEND
    if (!gfx_n) { rows[nr][0] = "SYSTEM"; rows[nr++][1] = cr->sub; }
#else
/* N64FE UI END */
    rows[nr][0] = "SYSTEM"; rows[nr++][1] = cr->sub;
/* N64FE UI BEGIN details panel: GRAPHICS takes the SYSTEM line (end) */
#endif
/* N64FE UI END */
    if (a && a->cat) {                                            /* verified database metadata only when present */
        if (a->cat->developer[0]) { rows[nr][0] = "DEVELOPER"; rows[nr++][1] = a->cat->developer; }
        if (a->cat->publisher[0]) { rows[nr][0] = "PUBLISHER"; rows[nr++][1] = a->cat->publisher; }
    }
    rows[nr][0] = "FILE"; rows[nr++][1] = g->name;
    rows[nr][0] = "SIZE"; rows[nr++][1] = sz;
    if (nr < 7) { rows[nr][0] = "SOURCE"; rows[nr++][1] = ui_rom_source(g->dir); }   /* UI-07: where THIS ROM was found (its scan root), not where its artwork came from; short label, no path */
    {   /* shared metadata grid (all consumer pages): label column = widest label + 22 px, values start together */
        int labw = 0, lh = ui_line_h(TK_SMALL) + 2;
        for (int i = 0; i < nr; i++) { int lw = ui_text_w(TK_SMALL, rows[i][0]); if (lw > labw) labw = lw; }
/* N64FE UI BEGIN details panel: label column fits the graphics label */
#if GUIREV2_N64_FRONTEND
        if (gfx_n) { int lw = ui_text_w(TK_SMALL, FE_GFXUI_ROW_LABEL); if (lw > labw) labw = lw; }
#endif
/* N64FE UI END */
        int vx = x + 32 + labw + 22, vw = x + w - 32 - vx;
        for (int i = 0; i < nr; i++) {
            int maxl = (rows[i][0][0] == 'F' || (rows[i][0][0] == 'S' && rows[i][0][1] == 'O')) ? 2 : 1;   /* FILE / SOURCE may take two lines */
            ui_text(fb, TK_SMALL, x + 32, yy, rows[i][0], al(C_TEXT_DIM, pa));
            int lines = ui_text_wrapped(fb, TK_SMALL, vx, yy, vw, rows[i][1], al(C_TEXT_SOFT, pa), maxl);
            yy += (lines > 1 ? lines : 1) * lh + 8;
        }
/* N64FE UI BEGIN details panel: the GRAPHICS row */
#if GUIREV2_N64_FRONTEND
        if (gfx_n) yy = fe_draw_gfx_row(fb, x, vx, yy, cr, gfx_sys, gfx_key, gfx_focus, pa);
#endif
/* N64FE UI END */
    }
    char cnt[40]; int ci = 0;
    ci += fmt_u(cnt + ci, idx + 1); for (const char *q = " of "; *q; q++) cnt[ci++] = *q; ci += fmt_u(cnt + ci, n_games);
    if (n_found > n_games) { for (const char *q = " (+"; *q; q++) cnt[ci++] = *q; ci += fmt_u(cnt + ci, n_found - n_games); for (const char *q = " not indexed)"; *q && ci < 38; q++) cnt[ci++] = *q; }
    cnt[ci] = 0;
    ui_text(fb, TK_SMALL, x + w - 32 - ui_text_w(TK_SMALL, cnt), y + h - 30, cnt, al(C_TEXT_DIM, pa));
    int by = y + h - N_ACTIONS * 50 - 36;
    if (by < yy + 6) by = yy + 6;
    for (int i = 0; i < N_ACTIONS; i++) {
        const char *label, *why = 0; int enabled = 1;
        switch (i) {
            case ACT_PLAY:   label = "Play";   enabled = g_play_enabled; why = g_play_why; break;   /* REV3.14g1: state and subtext come from the frame loop */
            case ACT_RESUME: label = "Resume"; enabled = 0; why = "no save states"; break;
            case ACT_FAV:    label = fav ? "Unfavorite" : "Favorite";                     /* UI-08: persistent when USB storage is available */
                             why = !g_fav_store ? "this session only" : g_fav_failed ? "USB write failed - session only" : fav ? "on the dashboard" : "pin to the dashboard"; break;
/* FABLE V1 BEGIN F4 words: the Settings hint */
#if GUIREV2_FABLE_V1
            default:         label = "Settings"; why = "sound and options"; break;
#else
/* FABLE V1 END */
            default:         label = "Settings"; why = "consumer menu"; break;
/* FABLE V1 BEGIN F4 words: the Settings hint (end) */
#endif
/* FABLE V1 END */
        }
/* N64FE UI BEGIN details panel: Play row note for experimental graphics */
#if GUIREV2_N64_FRONTEND
        if (i == ACT_PLAY && enabled && !why && gfx_n) why = fe_gfxui_play_note(gfx_sys, gfx_key);
#endif
/* N64FE UI END */
        int sel = (act_focus == i);
        uint32_t fill = sel ? argb_with_alpha(cr->accent, 0xC8) : enabled ? 0x70121C44u : 0x38121C44u;
        uint32_t edge = sel ? argb_with_alpha(C_WHITE, 0x90) : 0x50506AB0u;
        draw_ring_panel(fb, x + 32, by, w - 64, 42, 12, al(fill, pa), al(edge, pa), sel ? 2 : 1);
        if (sel) gui_draw_panel(fb, x + 32, by + 6, 4, 30, 2, al(C_WHITE, pa), 0);
        ui_text(fb, TK_UI, x + 56, by + 7, label, al((enabled || sel) ? C_WHITE : C_TEXT_DIM, pa));
        if (why) { int lw = ui_text_w(TK_UI, label); ui_text(fb, TK_SMALL, x + 56 + lw + 16, by + 12, why, al(sel ? C_TEXT : C_TEXT_DIM, pa)); }
        by += 50;
    }
/* N64FE UI BEGIN details panel: help line for the focused chip */
#if GUIREV2_N64_FRONTEND
    if (gfx_focus >= 0 && by - 8 <= y + h - 32)
        ui_text(fb, TK_SMALL, x + 32, y + h - 30, fe_gfxui_help(gfx_sys, gfx_key, gfx_focus), al(fe_gfxui_experimental(gfx_sys, gfx_key, gfx_focus) ? C_AMBER : C_TEXT_SOFT, pa));
#endif
/* N64FE UI END */
}
/* right column when the library is empty: honest system status */
static void draw_system_panel(fb_t *fb, int x, int y, int w, int h, const consumer_row *cr, const library_t *lib, int has_source, int act_focus, int pa)
{
    if (!g_page_baked) {
        draw_ring_panel(fb, x, y, w, h, 22, al(C_PANEL_HI, pa), al(C_EDGE, pa), 1);
        gui_draw_glow(fb, x + w - 60, y + 40, 110, al(argb_with_alpha(cr->accent, 0x40), pa), 0);
    }
    int yy = y + 26;
    ui_text(fb, TK_TILE, x + 32, yy, cr->sub, al(C_TEXT, pa)); yy += ui_line_h(TK_TILE) + 10;
    int px = pill(fb, x + 32, yy, cr->code, cr->accent, pa);
/* FABLE FE4 BEGIN F-6 system panel pill */
#if !GUIREV2_FE4
/* FABLE FE4 END */
    pill(fb, px, yy, cr->available ? "INSTALLED" : "NOT INSTALLED", cr->available ? C_GREEN : C_AMBER, pa);
/* FABLE FE4 BEGIN F-6 system panel pill (end) */
#else
    pill(fb, px, yy, cr->available ? "INSTALLED" : fe4_planned(cr) ? "COMING SOON" : "NOT INSTALLED", cr->available ? C_GREEN : fe4_planned(cr) ? C_SOON : C_AMBER, pa);
#endif
/* FABLE FE4 END */
    yy += 40;
    gui_draw_panel(fb, x + 32, yy, w - 64, 1, 1, al(0x40506AB0u, pa), 0); yy += 12;
    const char *rows[4][2] = {
/* FABLE FE4 BEGIN F-6 system panel row */
#if !GUIREV2_FE4
/* FABLE FE4 END */
        { "ADAPTER", cr->available ? "installed" : "not installed  -  browsing only" },
/* FABLE FE4 BEGIN F-6 system panel row (end) */
#else
        { "ADAPTER", cr->available ? "installed" : fe4_planned(cr) ? "coming soon  -  browsing only" : "not installed  -  browsing only" },
#endif
/* FABLE FE4 END */
        { "LIBRARY", has_source ? "Game Library" : "no source configured yet" },
        { "GAMES",   "0" },
        { "LAUNCH",  "not available in this build" },
    };
    for (int i = 0; i < 4; i++) {
        ui_text(fb, TK_SMALL, x + 32, yy, rows[i][0], al(C_TEXT_DIM, pa));
        ui_text_wrapped(fb, TK_SMALL, x + 130, yy, w - 162, rows[i][1], al(C_TEXT_SOFT, pa), 1);
        yy += 26;
    }
    int by = y + h - 50 - 36; if (by < yy + 6) by = yy + 6;
    int sel = (act_focus == ACT_SETTINGS);
    draw_ring_panel(fb, x + 32, by, w - 64, 42, 12, al(sel ? argb_with_alpha(cr->accent, 0xC8) : 0x70121C44u, pa), al(sel ? argb_with_alpha(C_WHITE, 0x90) : 0x50506AB0u, pa), sel ? 2 : 1);
    if (sel) gui_draw_panel(fb, x + 32, by + 6, 4, 30, 2, al(C_WHITE, pa), 0);
    int lw = ui_text(fb, TK_UI, x + 56, by + 7, "Settings", al(C_WHITE, pa));
/* FABLE V1 BEGIN F4 words: the Settings hint (wide card) */
#if GUIREV2_FABLE_V1
    ui_text(fb, TK_SMALL, x + 56 + lw + 16, by + 12, "sound and options", al(sel ? C_TEXT : C_TEXT_DIM, pa));
#else
/* FABLE V1 END */
    ui_text(fb, TK_SMALL, x + 56 + lw + 16, by + 12, "consumer menu", al(sel ? C_TEXT : C_TEXT_DIM, pa));
/* FABLE V1 BEGIN F4 words: the Settings hint (wide card) (end) */
#endif
/* FABLE V1 END */
}

/* ---- header: system branding (top of Image 3) ---------------------------- */
static void draw_page_header(fb_t *fb, const consumer_row *cr, const asset_img_t *brand, int n_games, int pa, int dy, int part /* 0 all, 1 static only, 2 dynamic only */)
{
    int y = 36 + dy;
    if (part == 2) goto dynamic_only;
    ui_text(fb, TK_TITLE, 73, y + 2, cr->sub, al(0x90000000u, pa));                           /* REV3.12o addendum: shadow -- the header sits over the hero */
    int tw = ui_text(fb, TK_TITLE, 72, y, cr->sub, al(C_TEXT, pa));
    int bx = 72 + tw + 24, bw = ui_text_w(TK_SMALL, cr->code) + 18;
    draw_ring_panel(fb, bx, y + 18, bw, 28, 14, al(argb_with_alpha(cr->accent, 0x30), pa), al(argb_with_alpha(cr->accent, 0xB0), pa), 1);
    ui_text(fb, TK_SMALL, bx + 9, y + 20, cr->code, al(C_TEXT, pa));
    gui_draw_panel(fb, 72, y + 78, 180, 3, 1, al(cr->accent, pa), 0);
    ui_text(fb, TK_SMALL, 73, y + 95, cr->tagline, al(0x80000000u, pa));
    ui_text(fb, TK_SMALL, 72, y + 94, cr->tagline, al(C_TEXT_SOFT, pa));
    int sx = 72, sy = y + 130;
/* FABLE FE4 BEGIN F-6 page header pill */
#if !GUIREV2_FE4
/* FABLE FE4 END */
    sx = pill(fb, sx, sy, cr->available ? "INSTALLED" : "NOT INSTALLED  -  BROWSING ONLY", cr->available ? C_GREEN : C_AMBER, pa);
/* FABLE FE4 BEGIN F-6 page header pill (end) */
#else
    sx = pill(fb, sx, sy, cr->available ? "INSTALLED" : fe4_planned(cr) ? "COMING SOON  -  BROWSING ONLY" : "NOT INSTALLED  -  BROWSING ONLY",
              cr->available ? C_GREEN : fe4_planned(cr) ? C_SOON : C_AMBER, pa);
#endif
/* FABLE FE4 END */
    char cnt[48]; int ci = 0;
    for (const char *q = "LIBRARY  -  "; *q; q++) cnt[ci++] = *q;
    ci += fmt_u(cnt + ci, n_games);
    for (const char *q = (n_games == 1) ? " GAME" : " GAMES"; *q; q++) cnt[ci++] = *q;
    cnt[ci] = 0;
    ui_text(fb, TK_SMALL, sx + 7, sy + 3, cnt, al(0x80000000u, pa));
    ui_text(fb, TK_SMALL, sx + 6, sy + 2, cnt, al(C_TEXT_DIM, pa));
    /* top navigation (C5): only the current-page "Library" pill. The Dashboard (O) and
     * Menu (R1) labels are gone -- the bottom controller-hint bar already advertises
     * them, and their button mappings are unchanged. Pill is a touch more subtle. */
    {
        int tw2 = ui_text_w(TK_UI, "Library") + 36;
        int nx = (fb->w - tw2) / 2, ny = 38 + dy;                    /* C5R1: centred horizontally */
        draw_ring_panel(fb, nx, ny - 6, tw2, 40, 20, al(argb_with_alpha(cr->accent, 0x24), pa), al(argb_with_alpha(cr->accent, 0x90), pa), 1);
        ui_text(fb, TK_UI, nx + 19, ny + 1, "Library", al(0x80000000u, pa));
        ui_text(fb, TK_UI, nx + 18, ny, "Library", al(C_TEXT, pa));
        if (brand) asset_blit_nn(fb, brand, fb->w - 48 - (int)brand->w * 3 / 4, 84 + dy, (int)brand->w * 3 / 4, (int)brand->h * 3 / 4, (u8)(pa > 255 ? 255 : pa));
        if (part == 1) return;
    }
  dynamic_only:
    {
        /* live audio status pill (real mixer state) */
        char st[96]; int n = 0;
        for (const char *q = "Ambient: "; *q; q++) st[n++] = *q;
        for (const char *q = (amix_mode() != AMIX_OFF && !amix_music_mute()) ? "Background Music" : "Off"; *q; q++) st[n++] = *q;
        for (const char *q = "   |   SFX: "; *q; q++) st[n++] = *q;
        for (const char *q = (amix_mode() != AMIX_OFF && !amix_sfx_mute()) ? "On" : "Off"; *q; q++) st[n++] = *q;
        st[n] = 0;
        int sw = ui_text_w(TK_SMALL, st) + 28, sx2 = fb->w - 48 - sw;
        draw_ring_panel(fb, sx2, 36 + dy, sw, 32, 16, al(0x80121C44u, pa), al(C_EDGE, pa), 1);
        ui_text(fb, TK_SMALL, sx2 + 14, 41 + dy, st, al(C_TEXT_SOFT, pa));
    }
}
/* UI-10: draw_page_legends (REV3.11 static legends baked into the page plate) retired -- draw_footer() is the one context-aware footer. */

/* ---- empty library: intentional, honest --------------------------------- */
static void draw_empty_state(fb_t *fb, const consumer_row *cr, const library_t *lib, int has_source, int pa)
{
    int w = 820, h = 250, x = 330, y = 480;
    draw_ring_panel(fb, x, y, w, h, 22, al(C_PANEL, pa), al(C_EDGE, pa), 1);
    gui_draw_panel(fb, x + 32, y + 34, 4, 44, 2, al(cr->accent, pa), 0);
    char t[96]; int n = 0;
    for (const char *q = "No "; *q; q++) t[n++] = *q;
    for (const char *q = cr->sub; *q && n < 80; q++) t[n++] = *q;
    for (const char *q = " games yet"; *q; q++) t[n++] = *q;
    t[n] = 0;
    ui_text(fb, TK_TILE, x + 56, y + 30, t, al(C_TEXT, pa));
    if (has_source) {
        ui_text(fb, TK_UI, x + 56, y + 96, "Add games to your library", al(C_TEXT_SOFT, pa));
        ui_text(fb, TK_SMALL, x + 56, y + 142, lib->resolved ? "Library scanning ready" : "Library scanning is currently unavailable", al(C_TEXT_DIM, pa));
    } else {
        ui_text(fb, TK_UI, x + 56, y + 96, "No library source is configured for this system yet.", al(C_TEXT_SOFT, pa));
/* FABLE V1 BEGIN F4 words: a system that cannot play yet */
#if GUIREV2_FABLE_V1
        ui_text(fb, TK_SMALL, x + 56, y + 142, cr->available ? "Browsing only." : "Not playable yet  -  browsing only.", al(C_AMBER, pa));
#else
/* FABLE V1 END */
        ui_text(fb, TK_SMALL, x + 56, y + 142, cr->available ? "Browsing only." : "Adapter not installed  -  browsing only.", al(C_AMBER, pa));
/* FABLE V1 BEGIN F4 words: a system that cannot play yet (end) */
#endif
/* FABLE V1 END */
    }
}

/* ---- consumer menu (Image 2) --------------------------------------------- */
static void draw_page_menu(fb_t *fb, int x, int y, int w, int h, const consumer_row *cr, int sel, int diag_on, int pa)
{
    if (!g_page_baked) {
        draw_ring_panel(fb, x, y, w, h, 22, al(C_PANEL_HI, pa), al(C_EDGE, pa), 1);
        gui_draw_glow(fb, x + w - 60, y + 40, 110, al(argb_with_alpha(cr->accent, 0x40), pa), 0);
    }
    char t[48]; int n = 0;
    for (const char *q = cr->name; *q && n < 30; q++) t[n++] = (char)((*q >= 'a' && *q <= 'z') ? *q - 32 : *q);
    for (const char *q = "  MENU"; *q; q++) t[n++] = *q;
    t[n] = 0;
    ui_text(fb, TK_SMALL, x + 32, y + 24, t, al(C_TEXT_DIM, pa));
/* FABLE V1 BEGIN M1 system menu: the visible-row counter */
#if GUIREV2_FABLE_V1
    int fv1_row = 0;
#endif
/* FABLE V1 END */
    for (int i = 0; i < N_PAGE_MENU; i++) {
        int ry = y + 66 + i * 58, avail = (cr->caps & g_page_menu[i].cap) != 0, selected = (sel == i);
/* FABLE V1 BEGIN F1 system menu: row pitch; M1: only the rows this system can use */
#if GUIREV2_FABLE_V1
        if (!avail) continue;                              /* a row this system cannot use is not shown at all */
        ry = y + 66 + fv1_row++ * PM_PITCH;
#endif
/* FABLE V1 END */
        if (selected) {
            gui_draw_glow(fb, x + w / 2, ry + 18, 90, al(argb_with_alpha(cr->accent, 0x50), pa), 0);
            draw_ring_panel(fb, x + 16, ry - 8, w - 32, 50, 12, al(argb_with_alpha(cr->accent, 0x48), pa), al(argb_with_alpha(cr->accent, 0xC0), pa), 1);
            gui_draw_panel(fb, x + 16, ry, 4, 34, 2, al(cr->accent, pa), 0);
            ui_text(fb, TK_UI, x + w - 44, ry + 2, ">", al(C_TEXT, pa));
        } else if (i < N_PAGE_MENU - 1) {
/* FABLE V1 BEGIN F1 system menu: separator at the new pitch */
#if GUIREV2_FABLE_V1
            gui_draw_panel(fb, x + 32, ry + PM_PITCH - 12, w - 64, 1, 1, al(0x30506AB0u, pa), 0);
#else
/* FABLE V1 END */
            gui_draw_panel(fb, x + 32, ry + 46, w - 64, 1, 1, al(0x30506AB0u, pa), 0);
/* FABLE V1 BEGIN F1 system menu: separator (end) */
#endif
/* FABLE V1 END */
        }
        ui_text(fb, TK_UI, x + 36, ry + 2, g_page_menu[i].label, al(selected ? C_WHITE : avail ? C_TEXT : C_TEXT_DIM, pa));
        const char *right = 0; char v[28];
        if (!avail) right = "UNAVAILABLE";
        else if (i == PM_AUDIO_ROW && amix_mode() != AMIX_OFF) {
/* FABLE V1 BEGIN F4 words: the volume summary (system menu) */
#if GUIREV2_FABLE_V1
            fv1_vol_text(v);
#else
/* FABLE V1 END */
            int k = 0; v[k++] = 'M'; v[k++] = ' '; k += fmt_u(v + k, amix_music_mute() ? 0 : amix_music_vol() * 100 / 256); v[k++] = '%';
/* FABLE V1 BEGIN F4 words: the volume summary (system menu) (end) */
#endif
/* FABLE V1 END */
/* FABLE V1 BEGIN F4 words: the volume summary (system menu, second half) */
#if GUIREV2_FABLE_V1
            right = v;
#else
/* FABLE V1 END */
            v[k++] = ' '; v[k++] = ' '; v[k++] = 'S'; v[k++] = ' '; k += fmt_u(v + k, amix_sfx_mute() ? 0 : amix_sfx_vol() * 100 / 256); v[k++] = '%'; v[k] = 0; right = v;
/* FABLE V1 BEGIN F4 words: the volume summary (system menu, second half) (end) */
#endif
/* FABLE V1 END */
        } else if (i == PM_DIAG_ROW) right = diag_on ? "ON" : "OFF";
        if (right) { int rw = ui_text_w(TK_SMALL, right); ui_text(fb, TK_SMALL, x + w - 36 - rw - (selected ? 26 : 0), ry + 9, right, al(selected ? C_TEXT : C_TEXT_DIM, pa)); }
    }
    (void)h;                                                                    /* UI-10: controller hints live in the footer */
}

/* ---- diagnostics overlay: real numbers only ------------------------------- */
static void draw_diag(fb_t *fb, int x, int y, const perf_t *p, int tier, const library_t *lib, const lib_source_t *src, int pa)
{
    int w = 680, h = 322;
    draw_ring_panel(fb, x, y, w, h, 16, al(0xD0080C20u, pa), al(C_EDGE, pa), 1);
    ui_text(fb, TK_SMALL, x + 20, y + 14, "DIAGNOSTICS  (last 60-frame window)", al(C_TEXT_DIM, pa));
    char b[96]; int n; int yy = y + 44;
    n = 0; for (const char *q = "FPS x100 "; *q; q++) b[n++] = *q; n += fmt_u(b + n, (int)p->last_fps_x100); for (const char *q = "    CPU "; *q; q++) b[n++] = *q; n += fmt_u(b + n, (int)p->last_cpu_us); for (const char *q = " us"; *q; q++) b[n++] = *q; b[n] = 0;
    ui_text(fb, TK_SMALL, x + 20, yy, b, al(C_TEXT, pa)); yy += 26;
    n = 0; for (const char *q = "anim "; *q; q++) b[n++] = *q; n += fmt_u(b + n, (int)p->last_anim_us); for (const char *q = " us   fog "; *q; q++) b[n++] = *q; n += fmt_u(b + n, (int)p->last_fog_us); for (const char *q = " us   tier "; *q; q++) b[n++] = *q; n += fmt_u(b + n, tier); b[n] = 0;
    ui_text(fb, TK_SMALL, x + 20, yy, b, al(C_TEXT, pa)); yy += 26;
    n = 0; for (const char *q = "fog velocity "; *q; q++) b[n++] = *q; { int v = fog_velocity_px_s(); if (v < 0) { b[n++] = '-'; v = -v; } n += fmt_u(b + n, v); } for (const char *q = " px/s   est px anim "; *q; q++) b[n++] = *q; n += fmt_u(b + n, (int)anim_pixels_est(tier)); for (const char *q = " fog "; *q; q++) b[n++] = *q; n += fmt_u(b + n, (int)fog_pixels_est(tier)); b[n] = 0;
    ui_text(fb, TK_SMALL, x + 20, yy, b, al(C_TEXT, pa)); yy += 26;
    n = 0; for (const char *q = "assets "; *q; q++) b[n++] = *q; n += fmt_u(b + n, (int)(assets_bytes() / 1024)); for (const char *q = " KB   art "; *q; q++) b[n++] = *q; n += fmt_u(b + n, (int)(assets_art_bytes() / 1024)); for (const char *q = " KB   catalog "; *q; q++) b[n++] = *q; n += fmt_u(b + n, (int)assets_art_count()); for (const char *q = "   mixer "; *q; q++) b[n++] = *q;
    { const char *mx = amix_mode() == AMIX_THREADED ? "threaded" : amix_mode() == AMIX_MAINTHREAD ? "main" : "off"; for (const char *q = mx; *q; q++) b[n++] = *q; }
    b[n] = 0;
    ui_text(fb, TK_SMALL, x + 20, yy, b, al(C_TEXT, pa)); yy += 26;
    { u32 hi, mi, lo, ev, re; artc_stats(&hi, &mi, &lo, &ev, &re);
      const char *mode_s = artc_mode() == ARTC_THREADED ? "threaded" : artc_mode() == ARTC_SYNC ? "sync" : "off";
      n = 0;
      for (const char *q = "art cache "; *q; q++) { b[n++] = *q; }
      for (const char *q = mode_s; *q; q++) { b[n++] = *q; }
      for (const char *q = "  resident "; *q; q++) { b[n++] = *q; }
      n += fmt_u(b + n, (int)re);
      for (const char *q = "  loads "; *q; q++) { b[n++] = *q; }
      n += fmt_u(b + n, (int)lo);
      for (const char *q = "  evict "; *q; q++) { b[n++] = *q; }
      n += fmt_u(b + n, (int)ev);
      for (const char *q = "  miss "; *q; q++) { b[n++] = *q; }
      n += fmt_u(b + n, (int)mi);
      b[n] = 0;
      ui_text(fb, TK_SMALL, x + 20, yy, b, al(C_TEXT, pa)); yy += 26; }
    /* USB-only on-screen fault code. No dependency on UDP port 9027. */
    {
        const char *st = usbmount_diagnostic();
        n = 0;
        for (const char *q = "LUAp0rt USB v5: "; *q; q++) b[n++] = *q;
        for (const char *q = st; *q && n < 63; q++) b[n++] = *q;
        s32 rc = usbmount_diagnostic_rc();
        if (rc) {
            static const char hx[] = "0123456789ABCDEF";
            for (const char *q = "  rc=0x"; *q; q++) b[n++] = *q;
            for (int sh = 28; sh >= 0; sh -= 4) b[n++] = hx[((u32)rc >> sh) & 15];
        }
        int drives = usbmount_diagnostic_drives();
        if (drives >= 0 && n < 75) {
            for (const char *q = "  n="; *q; q++) b[n++] = *q;
            n += fmt_u(b + n, drives);
        }
        b[n] = 0;
        ui_text(fb, TK_SMALL, x + 20, yy, b,
                al(usbmount_point() ? C_GREEN : C_AMBER, pa));
        yy += 26;
    }
    /* One-time ROM read/seek result: independent of mount and listing. */
    {
        n = 0;
        for (const char *q = "ROM IO v5: "; *q; q++) b[n++] = *q;
        const char *st = luaport_rom_probe_status();
        for (const char *q = st; *q && n < 60; q++) b[n++] = *q;
        s32 rc = luaport_rom_probe_rc();
        if (rc) {
            static const char hx[] = "0123456789ABCDEF";
            for (const char *q = " rc=0x"; *q; q++) b[n++] = *q;
            for (int sh = 28; sh >= 0; sh -= 4) b[n++] = hx[((u32)rc >> sh) & 15];
        }
        b[n] = 0;
        ui_text(fb, TK_SMALL, x + 20, yy, b,
                al(luaport_rom_probe_read_bytes() ? C_GREEN : C_AMBER, pa));
        yy += 26;
    }
    if (src && src->roots[0]) {
        for (int r = 0; r < lib->n_roots && r < LIB_MAX_ROOTS && yy < y + h - 24; r++) {
            n = 0; for (const char *q = src->roots[r]; *q && n < 40; q++) b[n++] = *q; for (const char *q = "  ->  "; *q; q++) b[n++] = *q;
            if (lib->root_games[r] < 0) { for (const char *q = "errno "; *q; q++) b[n++] = *q; n += fmt_u(b + n, (int)(lib->root_rc[r] & 0xFF)); }
            else { n += fmt_u(b + n, lib->root_games[r]); for (const char *q = " games"; *q; q++) b[n++] = *q; }
            b[n] = 0;
            ui_text(fb, TK_SMALL, x + 20, yy, b, al(lib->root_games[r] < 0 ? C_TEXT_DIM : C_GREEN, pa)); yy += 24;
        }
/* FABLE V1 BEGIN F4 words: a system with no games folder */
#if GUIREV2_FABLE_V1
    } else ui_text(fb, TK_SMALL, x + 20, yy, "No games folder for this system", al(C_TEXT_DIM, pa));
#else
/* FABLE V1 END */
    } else ui_text(fb, TK_SMALL, x + 20, yy, "no library roots for this consumer", al(C_TEXT_DIM, pa));
/* FABLE V1 BEGIN F4 words: a system with no games folder (end) */
#endif
/* FABLE V1 END */
}

/* ---- the universal consumer page ----------------------------------------- */
typedef struct { int i, ba; int32_t d, ad, ol, orr; const asset_img_t *bx; } shelf_case_t;   /* one visible case on the shelf */
static void draw_consumer_page(fb_t *fb, int ci, const library_t *lib, int fc, int32_t off_q8, const page_state_t *ps,
                               const asset_img_t *brand, const perf_t *perf, int anim_tier, int pa)
{
    const consumer_row *cr = &g_consumers[ci];
    int e = 256 - pa, dy = -((e * 40) >> 8), dx = (e * 90) >> 8;
    int has_source = g_lib_meta[ci].roots[0] != 0;
    /* static header + legends live in the baked plate; only the status pill is live */
    draw_page_header(fb, cr, brand, lib->n_games, pa, dy, g_page_baked ? 2 : 0);
    const int ix = PAGE_IX + dx, iy = PAGE_IY, iw = PAGE_IW, ih = PAGE_IH;
    if (lib->n_games > 0) {
        int cscale = 200 + ((56 * pa) >> 8);                     /* cases grow in during the transition */
        if (!g_page_baked) gui_draw_glow(fb, FLOW_CX, FLOW_FLOOR + 60, 220, al(argb_with_alpha(cr->accent, 0x38), pa), 0);
        for (int d = -6; d <= 6; d++) {                          /* prefetch one beyond the visible window */
            int i = fc + d; if (i < 0 || i >= lib->n_games) continue;
            if (d < -5 || d > 5) artc_prefetch(ci, lib->items[i].art_key, ARTC_BX, g_frame);
        }
        uint32_t wobble = (uint32_t)g_frame * 0x02800000u;              /* reflection shimmer clock */
        /* Gather the visible cases, then paint them in DEPTH order (|d|, far to
         * near), not in focus-index order: during a scroll the nearest case is
         * not the one at the focus index, and REV3.12f's index-ordered loop both
         * painted it first (a farther case overdrew it) and clipped it against a
         * farther case for the first frames of every step — the flicker.
         * Each case is clipped to the columns its nearer neighbour on the same
         * side leaves uncovered (+16 px under that neighbour's rounded corners)
         * once that neighbour is >= 94 % opaque. */
        shelf_case_t sc[2 * FLOW_RINGS + 3]; int ns = 0;
        flow3d_set_bounds(0, PAGE_IX - 20);                                      /* REV3.12o addendum: nothing of the shelf (faces, sides, shadows, reflections) draws past the info panel's gap */
        dcov_tick();                                                            /* REV3.12l: publish finished fronts, post queued bakes */
        for (int i = fc - FLOW_RINGS - 1; i <= fc + FLOW_RINGS + 1; i++) {
            if (i < 0 || i >= lib->n_games) continue;
            int32_t d_q8 = (int32_t)(i - fc) * 256 + off_q8, ad = d_q8 < 0 ? -d_q8 : d_q8;
            if (ad > FLOW_RINGS * 256 + 200) {                                    /* ring 5: about to enter -> prefetch its default front if it has no artwork */
                if (!artc_has(ci, lib->items[i].art_key, ARTC_BX)) dcov_prefetch(ci, GE(lib, i), GA(lib, i), cr);
                continue;
            }
            int ba; const asset_img_t *bx = art_image(ci, GA(lib, i), ARTC_BX, &ba);
            case_geom_t cg; flow_layout(d_q8, cscale, bx ? (int)bx->w : cr->front_w, bx ? (int)bx->h : cr->front_h, cr->front_h, cr->thick, &cg);
            sc[ns].i = i; sc[ns].ba = ba; sc[ns].d = d_q8; sc[ns].ad = ad; sc[ns].bx = bx;
            sc[ns].ol = cg.sx1 > cg.sx0 && cg.sx0 < cg.x0 ? cg.sx0 : cg.x0; sc[ns].orr = cg.sx1 > cg.sx0 && cg.sx1 > cg.x1 ? cg.sx1 : cg.x1;
            ns++;
        }
        for (int k = 1; k < ns; k++) { shelf_case_t t = sc[k]; int j = k - 1; while (j >= 0 && sc[j].ad < t.ad) { sc[j + 1] = sc[j]; j--; } sc[j + 1] = t; }
        for (int k = ns - 1; k >= 0; k--) {                                       /* REV3.12n: texture requests nearest FIRST, so the shared bake budget serves the cases that matter;
                                                                                    * the painter below (far -> near) then only hits the caches */
            shelf_case_t *c = &sc[k]; const game_entry_t *g = GE(lib, c->i); const game_art_t *a = GA(lib, c->i);
            asset_img_t dimg; const asset_img_t *bx = c->bx ? c->bx : dcov_get(ci, g, a, cr, &dimg);
            int W = bx ? (int)bx->w : cr->front_w, H = bx ? (int)bx->h : cr->front_h;
            case_geom_t cg; flow_layout(c->d, cscale, W, H, cr->front_h, cr->thick, &cg);
            if (cg.sx1 <= cg.sx0 || (k == ns - 1 && c->ad <= 64)) continue;         /* no visible side / the selected case's reflective edge */
            uint32_t dom = bx ? artc_dominant(ci, a->key, ARTC_BX) : 0, tint = dom ? dom : (cr->accent & 0x00FFFFFFu);
            asset_img_t simg; spine_get(ci, g, a, cr->thick, H > SPINE_MAX_H ? SPINE_MAX_H : H, tint, bx, cg.sx0 < cg.x0, c->ad >> 8, &simg);
        }
        for (int k = 0; k < ns; k++) {
            shelf_case_t *c = &sc[k]; int clipped = 0;
            if (k < ns - 1 && c->ad >= 64) {
                int side = c->d < 0 ? -1 : 1; shelf_case_t *nb = 0;
                for (int j = k + 1; j < ns; j++) { int sj = sc[j].d < 0 ? -1 : 1; if (sc[j].ad < 128 || sj == side) { nb = &sc[j]; break; } }
                if (nb && (nb->bx ? nb->ba >= 0xF0 : 1)) {
                    if (side < 0) flow3d_set_clip(-(1 << 29), nb->ol + 16); else flow3d_set_clip(nb->orr - 16, 1 << 29);
                    clipped = 1;
                }
            }
            draw_case3d(fb, c->d, k == ns - 1 ? (cscale * g_launch_pop_q8) >> 8 : cscale,   /* REV3.15g3a: only the selected case pops; 256 while browsing */
                        GE(lib, c->i), GA(lib, c->i), c->bx, c->ba, cr, k == ns - 1, pa, game_is_fav(lib, c->i), wobble, ci);
            if (clipped) flow3d_set_clip(0, 0);
        }
        flow3d_set_bounds(0, 0);                                                 /* REV3.12o addendum: bounds off for everything else */
        fog_draw_timed(fb, anim_tier);                            /* mist over the bases, parted at the focus */
        if (fc > 0)                 ui_text(fb, TK_TITLE, 24, FLOW_YC - 30, "<", al(argb_with_alpha(C_TEXT, 0x90), pa));
        if (fc + 1 < lib->n_games)  ui_text(fb, TK_TITLE, 1262, FLOW_YC - 30, ">", al(argb_with_alpha(C_TEXT, 0x90), pa));
        {   /* UI-05: alphabetical sections replace the REV3.12 position dots. The current section is a lit
               pill with a thin marker for the position inside it; empty sections are dim (L2/R2 skip them). */
            int cur = ui_alpha_bucket_of_index(lib->bucket_first, lib->bucket_count, fc);
            int gapx = 78, x0 = FLOW_CX - (UI_ALPHA_N - 1) * gapx / 2, ly = FLOW_FLOOR + 70;
            for (int b = 0; b < UI_ALPHA_N; b++) {
                const char *lab = ui_alpha_label(b); int lw = ui_text_w(TK_SMALL, lab), lx = x0 + b * gapx - lw / 2;
                if (b == cur) {
                    draw_ring_panel(fb, lx - 12, ly - 3, lw + 24, 28, 14, al(argb_with_alpha(GLOW_HALO, 0x34), pa), al(argb_with_alpha(GLOW_CORE, 0xB8), pa), 1);
                    ui_text(fb, TK_SMALL, lx, ly, lab, al(C_WHITE, pa));
                    int cnt = lib->bucket_count[b];
                    if (cnt > 1) { int pos = fc - lib->bucket_first[b], bw = lw + 24 - 8; gui_draw_panel(fb, lx - 12 + 4 + bw * pos / (cnt - 1) - 3, ly + 29, 8, 2, 1, al(GLOW_CORE, pa), 0); }
                } else {
                    ui_text(fb, TK_SMALL, lx, ly, lab, al(lib->bucket_count[b] > 0 ? 0xB8AAB0D0u : 0x40AAB0D0u, pa));
                }
            }
        }
        if (ps->region == PG_MENU) draw_page_menu(fb, ix, iy, iw, ih, cr, ps->menu_idx, ps->diag_on, pa);
        else {
            int ia; const asset_img_t *im = art_image(ci, GA(lib, fc), ARTC_SN, &ia);
            if (!im) im = art_image(ci, GA(lib, fc), ARTC_BX, &ia);
            draw_info_panel2(fb, ix, iy, iw, ih, GE(lib, fc), GA(lib, fc), im, ia, cr, lib->n_games, lib->n_found, fc,
                             ps->region == PG_ACTIONS ? ps->action_idx : -1, game_is_fav(lib, fc), pa);
        }
    } else {
        fog_draw_timed(fb, anim_tier);
        draw_empty_state(fb, cr, lib, has_source, pa);
        if (ps->region == PG_MENU) draw_page_menu(fb, ix, iy, iw, ih, cr, ps->menu_idx, ps->diag_on, pa);
        else draw_system_panel(fb, ix, iy, iw, ih, cr, lib, has_source, ps->region == PG_ACTIONS ? ACT_SETTINGS : -1, pa);
    }
    if (ps->diag_on) { u64 td0 = plat_time_us(); draw_diag(fb, 48, 236, perf, anim_tier, lib, &g_lib_meta[ci], pa); g_diag_us += plat_time_us() - td0; g_diag_drawn = 1; }   /* REV3.13u2: timed, drawn exactly as before */
}

/* ---- hero plate blit: 665x380 -> 1330x760, blended once per 2x2 block ----
 * The plate is pre-blurred and the backdrop beneath it is smooth, so one
 * blend per source pixel (against the top-left destination) is invisible and
 * costs a quarter of the per-pixel version. alpha 255 = store. */
/* REV3.12p: the hero footprint (2*w x 2*h at 0,0) composed in ONE pass: the destination is read from the plate
 * (not from a frame that was just copied from the same plate) and the 2x2 block is written as two 64-bit stores.
 * Rows covered by the hero are therefore never written twice; the caller copies only the uncovered part of the
 * plate (hero_plate_copy_rest). alpha 255 = store-only. Same arithmetic as hero_blit2x -> identical pixels. */
static void hero_compose(fb_t *fb, const u32 *plate, const asset_img_t *im, int alpha) {
    int w = (int)im->w, h = (int)im->h;
    if (w * 2 > fb->w) w = fb->w / 2;
    if (h * 2 > fb->h) h = fb->h / 2;
    for (int sy = 0; sy < h; sy++) {
        const u32 *src = im->px + (ptrdiff_t)sy * im->w;
        const u32 *p0 = plate + (ptrdiff_t)(sy * 2) * SCR_W, *p1 = p0 + SCR_W;
        u64 *d0 = (u64 *)(fb->pixels + (ptrdiff_t)(sy * 2) * fb->pitch), *d1 = (u64 *)((u32 *)d0 + fb->pitch);
        u32 ramp = sy < h - 70 ? 256 : (u32)(h - sy) * 256 / 70;
        for (int sx = 0; sx < w; sx++) {
            u32 sp = src[sx], a = sp >> 24;
            a = alpha >= 255 ? a : ((a * (u32)(alpha + 1)) >> 8);
            a = (a * ramp) >> 8;
            if (!a) { d0[sx] = ((const u64 *)p0)[sx]; continue; }                 /* uncovered: the plate (row 1 is duplicated from row 0 below; the plate's two rows are equal there since the hero is 2x) */
            u32 out;
            if (a >= 255) out = 0xFF000000u | (sp & 0x00FFFFFFu);
            else {
                u32 dd = p0[sx * 2], inv = 255 - a;
                u32 r = (((sp >> 16) & 0xFF) * a + ((dd >> 16) & 0xFF) * inv) >> 8, g = (((sp >> 8) & 0xFF) * a + ((dd >> 8) & 0xFF) * inv) >> 8, b = ((sp & 0xFF) * a + (dd & 0xFF) * inv) >> 8;
                out = 0xFF000000u | (r << 16) | (g << 8) | b;
            }
            d0[sx] = ((u64)out << 32) | out;                                    /* REV3.12q: one row of pairs ... */
        }
        if (2 * w < SCR_W) {                                                     /* the rest of these two rows: plate (64-bit copies) */
            u64 *q0 = (u64 *)((u32 *)d0 + 2 * w), *q1 = (u64 *)((u32 *)d1 + 2 * w); const u64 *s0 = (const u64 *)(p0 + 2 * w), *s1 = (const u64 *)(p1 + 2 * w); int n = (SCR_W - 2 * w) / 2;
            for (int x = 0; x < n; x++) { q0[x] = s0[x]; q1[x] = s1[x]; }
        }
        for (int x = 0; x < w; x++) d1[x] = d0[x];                              /* ... then the second row is a straight 64-bit copy of the first (sequential, write-combining friendly) */
    }
}
static void hero_plate_copy_rest(u32 *dst, const u32 *src, int rows) {        /* rows `rows`..SCR_H of the plate */
    u64 *d = (u64 *)(dst + (ptrdiff_t)rows * SCR_W); const u64 *s = (const u64 *)(src + (ptrdiff_t)rows * SCR_W); u32 n = (u32)((SCR_W * (SCR_H - rows)) / 2);
    for (u32 i = 0; i < n; i += 4) { d[i] = s[i]; d[i+1] = s[i+1]; d[i+2] = s[i+2]; d[i+3] = s[i+3]; }
}
static void hero_blit2x(fb_t *fb, const asset_img_t *im, int alpha) {
    if (!im || alpha <= 0) return;
    int w = (int)im->w, h = (int)im->h;
    if (w * 2 > fb->w) w = fb->w / 2;
    if (h * 2 > fb->h) h = fb->h / 2;
    for (int sy = 0; sy < h; sy++) {
        const u32 *src = im->px + (ptrdiff_t)sy * im->w;
        u32 *d0 = fb->pixels + (ptrdiff_t)(sy * 2) * fb->pitch, *d1 = d0 + fb->pitch;
        u32 ramp = sy < h - 70 ? 256 : (u32)(h - sy) * 256 / 70;                /* REV3.12n: feather the plate's last 140 screen rows into the floor -- no hard horizontal cut */
        for (int sx = 0; sx < w; sx++) {
            u32 sp = src[sx], a = sp >> 24; if (!a) continue;
            a = alpha >= 255 ? a : ((a * (u32)(alpha + 1)) >> 8);
            a = (a * ramp) >> 8; if (!a) continue;
            u32 out;
            if (a >= 255) out = 0xFF000000u | (sp & 0x00FFFFFFu);
            else {
                u32 d = d0[sx * 2], inv = 255 - a;
                u32 r = (((sp >> 16) & 0xFF) * a + ((d >> 16) & 0xFF) * inv) >> 8, g = (((sp >> 8) & 0xFF) * a + ((d >> 8) & 0xFF) * inv) >> 8, b = ((sp & 0xFF) * a + (d & 0xFF) * inv) >> 8;
                out = 0xFF000000u | (r << 16) | (g << 8) | b;
            }
            d0[sx * 2] = out; d0[sx * 2 + 1] = out; d1[sx * 2] = out; d1[sx * 2 + 1] = out;
        }
    }
}
static void rows_copy(u32 *dst, const u32 *src, int r0, int r1) {           /* REV3.12r2: rows r0..r1 (frame pitch) */
    u64 *d = (u64 *)(dst + (ptrdiff_t)r0 * SCR_W); const u64 *s = (const u64 *)(src + (ptrdiff_t)r0 * SCR_W); u32 n = (u32)((SCR_W * (r1 - r0)) / 2);
    for (u32 i = 0; i < n; i += 4) { d[i] = s[i]; d[i+1] = s[i+1]; d[i+2] = s[i+2]; d[i+3] = s[i+3]; }
}
static void region_copy(u32 *dst, const u32 *src, int rows) {              /* top `rows` of the frame */
    u64 *d = (u64 *)dst; const u64 *s = (const u64 *)src; u32 n = (u32)(SCR_W * rows / 2);
    for (u32 i = 0; i < n; i += 4) { d[i] = s[i]; d[i+1] = s[i+1]; d[i+2] = s[i+2]; d[i+3] = s[i+3]; }
}

/* REV3.12r2: a hero buffer (760 rows) + the page plate below it -> one full frame; same traffic as one plate copy */
static void hero_rows_copy(u32 *dst, const u32 *hero_rows, const u32 *plate) { region_copy(dst, hero_rows, HERO_PLATE_ROWS); hero_plate_copy_rest(dst, plate, HERO_PLATE_ROWS); }
/* ---- page plate: backdrop + the static, accent-tinted page bodies --------- */
/* REV3.12r: hero plate pipeline. Every crossfade step and the final hero plate are composed on the LOADER thread into one of
 * two scratch plates (full 1920x1080, hero footprint composed over the page plate, rows below copied). The render thread only
 * copies a finished plate -- exactly the cost of a rest frame -- and the final plate becomes the hero plate by pointer swap.
 * The step for the next frame is posted one frame ahead; if the loader thread is busy (default-box bake) or late, the plate
 * shown last is held for a frame (the fade progresses by time, so a held frame never shows a wrong image). */
static struct { u32 *dst; const u32 *plate; const asset_img_t *im; int alpha; } g_hero_job;
static void hero_job_run(void *arg) {
    (void)arg; fb_t t = { .pixels = g_hero_job.dst, .w = SCR_W, .h = HERO_PLATE_ROWS, .pitch = SCR_W };   /* REV3.12r2: the buffer holds the hero rows only */
    if (g_hero_job.im) { int hr = 2 * (int)(g_hero_job.im->h > HERO_H ? HERO_H : g_hero_job.im->h); hero_compose(&t, g_hero_job.plate, g_hero_job.im, g_hero_job.alpha); if (hr < HERO_PLATE_ROWS) rows_copy(g_hero_job.dst, g_hero_job.plate, hr, HERO_PLATE_ROWS); }
    else region_copy(g_hero_job.dst, g_hero_job.plate, HERO_PLATE_ROWS);
}
/* the REV3.12o-q crossfade curve: elapsed hd (ms) -> image and alpha (old fades out over 120 ms, new fades in over 140 ms) */
static const asset_img_t *hero_step(uint32_t hd, const asset_img_t *old, const asset_img_t *nw, int *al) {
    if (hd < 120) { *al = 255 - (int)(hd * 255 / 120); return old; }
    *al = hd < 260 ? (int)((hd - 120) * 255 / 140) : 255; return nw;
}
static u32 g_hero_steps, g_hero_finals, g_hero_holds_busy, g_hero_holds_late;   /* REV3.12r pipeline statistics (per PERF window) */
static struct { u32 *plate; u32 *hero_plate; const u32 *bg; const consumer_row *cr; const asset_img_t *brand; int n_games; } g_bake_job;
static void bake_page_plate(u32 *plate, const u32 *bg, const consumer_row *cr);
static void bake_job_run(void *arg) {
    (void)arg; bake_page_plate(g_bake_job.plate, g_bake_job.bg, g_bake_job.cr);
    {   /* static header (title, code, rule, tagline, count, nav row, console art) + legends */
        fb_t pf = { .pixels = g_bake_job.plate, .w = SCR_W, .h = SCR_H, .pitch = SCR_W };
        draw_page_header(&pf, g_bake_job.cr, g_bake_job.brand, g_bake_job.n_games, 256, 0, 1);
    }
    if (g_bake_job.hero_plate) region_copy(g_bake_job.hero_plate, g_bake_job.plate, HERO_PLATE_ROWS);   /* hero buffer starts as the plain plate's hero rows (REV3.12r2: 760 rows) */
}
static void bake_page_plate(u32 *plate, const u32 *bg, const consumer_row *cr) {
    fb_copy(plate, bg);
    fb_t pf = { .pixels = plate, .w = SCR_W, .h = SCR_H, .pitch = SCR_W };
    gui_draw_glow(&pf, FLOW_CX, FLOW_FLOOR + 60, 220, argb_with_alpha(cr->accent, 0x38), 0);
    draw_ring_panel(&pf, PAGE_IX, PAGE_IY, PAGE_IW, PAGE_IH, 22, C_PANEL_HI, C_EDGE, 1);
    gui_draw_glow(&pf, PAGE_IX + PAGE_IW - 60, PAGE_IY + 40, 110, argb_with_alpha(cr->accent, 0x40), 0);
}

/* ---- art cache: PS5 ops (libkernel through the gadget) ------------------- */
struct artc_ctx_s;
static s32 artc_ps5_open(void *c, const char *path) { struct { void *G, *open; } *x = c; return (s32)NC(x->G, x->open, (u64)path, 0, 0, 0, 0, 0); }
static s64 artc_ps5_pread(void *c, s32 fd, void *buf, u64 len, u64 off) {
    struct { void *G, *open, *pread, *lseek, *read; } *x = c;
    if (x->pread) return (s64)NC(x->G, x->pread, (u64)fd, (u64)buf, len, off, 0, 0);
    if ((s64)NC(x->G, x->lseek, (u64)fd, off, 0, 0, 0, 0) < 0) return -1;          /* loader thread is the fd's only user */
    u64 got = 0;
    while (got < len) { s64 r = (s64)NC(x->G, x->read, (u64)fd, (u64)((u8 *)buf + got), len - got, 0, 0, 0); if (r <= 0) return (s64)got; got += (u64)r; }
    return (s64)got;
}
static void artc_ps5_close(void *c, s32 fd) { struct { void *G, *open, *pread, *lseek, *read, *close; } *x = c; NC(x->G, x->close, (u64)fd, 0, 0, 0, 0, 0); }
static void artc_ps5_sleep(void *c, u32 us) { struct { void *G, *open, *pread, *lseek, *read, *close, *usleep; } *x = c; if (x->usleep) NC(x->G, x->usleep, us, 0, 0, 0, 0, 0); }
static int  artc_ps5_thread(void *c, void *(*entry)(void *), void *arg) {
    struct { void *G, *open, *pread, *lseek, *read, *close, *usleep, *create; } *x = c;
    if (!x->create) return -1;
    g_loader_thr = 0;
    g_loader_entry = entry; __atomic_store_n(&g_loader_exited, 0, __ATOMIC_RELEASE);   /* REV3.14g1: the trampoline reports when the thread function has really returned */
    s32 rc = (s32)NC(x->G, x->create, (u64)&g_loader_thr, 0, (u64)loader_trampoline, (u64)arg, (u64)"luaport_art_loader", 0);
    if (!(rc == 0 && g_loader_thr)) { g_loader_thr = 0; __atomic_store_n(&g_loader_exited, 1, __ATOMIC_RELEASE); }
    return (rc == 0 && g_loader_thr) ? 0 : -1;
}

/* G5: join the art loader thread once its function has returned. Returns the
   scePthreadJoin result (0 = joined), -1 when no thread is pending, -2 when the
   thread has not exited (NOT joined -- joining would block on it), -3 when the
   symbol is missing. */
static int loader_join(void *G, void *D) {
    if (!g_loader_thr) return -1;
    if (!__atomic_load_n(&g_loader_exited, __ATOMIC_ACQUIRE)) return -2;
    void *join = SYM(G, D, LIBKERNEL_HANDLE, "scePthreadJoin");
    if (!join) return -3;
    s32 rc = (s32)NC(G, join, g_loader_thr, 0, 0, 0, 0, 0);
    if (rc == 0) g_loader_thr = 0;
    return rc;
}

/* REV3.16g5b: the default_thread_stack() helper (G5 run 2 verdict §6 Option A) was
   removed here. On PS5 FW 7.61 its attr-probe path (SYM + scePthreadAttr{Init,
   Getstacksize,Destroy}) crashed the frontend between arena allocation and VIDEO
   bring-up, reproducibly in two SWRR sends on 2026-11-10. The diagnostic it fed
   (per-entry flex cost of an unjoined worker thread) can be read directly off the
   `SHELL FLEX NPRE fe` -> `SHELL FLEX NPOST fe` deltas emitted every cycle. */

/* ---- REV3.15g3a: launch splash + audio fade as loader-thread jobs ------------ */
static int lfx_text_cb(fb_t *fb, int kind, int x, int y, const char *t, u32 c) { return ui_text(fb, kind, x, y, t, c); }
static int lfx_textw_cb(int kind, const char *t) { return ui_text_w(kind, t); }
static int lfx_lineh_cb(int kind) { return ui_line_h(kind); }
static void splash_job_run(void *arg) { (void)arg; lfx_bake_splash(&g_splash_job.fb, &g_splash_job.tx); __atomic_store_n(&g_splash_done, 1, __ATOMIC_RELEASE); }
static void astop_job_run(void *arg) { (void)arg; u64 t0 = plat_time_us(); amix_stop(g_astop_job.G, g_astop_job.D); g_astop_job.us = plat_time_us() - t0; __atomic_store_n(&g_astop_done, 1, __ATOMIC_RELEASE); }

/* ---------------------------------------------------------------- main ---- */
__attribute__((section(".text._start"), force_align_arg_pointer))
void _start(u64 eboot_base, u64 dlsym_addr, struct ext_args *ext)
{
    void *G = (void *)(eboot_base + GADGET_OFFSET);
    void *D = (void *)dlsym_addr;

    ext->step = 1;
    void *early_sendto = SYM(G, D, LIBKERNEL_HANDLE, "sendto");
    s32   early_fd     = ext->log_fd;
    u8   *early_sa     = ext->log_addr;
    bmsg(G, early_sendto, early_fd, early_sa, "LUAport GUIREV2: native entry, step", 1);

    void *mmap   = SYM(G, D, LIBKERNEL_HANDLE, "mmap");
    void *munmap = SYM(G, D, LIBKERNEL_HANDLE, "munmap");
    if (!mmap) { bmsg(G, early_sendto, early_fd, early_sa, "LUAport GUIREV2: FATAL no mmap, status", (u64)(s64)GUIREV2_ST_NO_MMAP); ext->status = GUIREV2_ST_NO_MMAP; return; }
    if (!boot_data_region(G, mmap, munmap, early_sendto, early_fd, early_sa)) {
        bmsg(G, early_sendto, early_fd, early_sa, "LUAport GUIREV2: FATAL boot_data_region, status", (u64)(s64)GUIREV2_ST_BOOT_FAILED);
        ext->status = GUIREV2_ST_BOOT_FAILED; return;
    }
    ext->step = 2;
    bmsg(G, early_sendto, early_fd, early_sa, "LUAport GUIREV2: relocations OK, step", 2);

    void *gettod = SYM(G, D, LIBKERNEL_HANDLE, "gettimeofday");
    void *sendto = SYM(G, D, LIBKERNEL_HANDLE, "sendto");
    void *kopen  = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelOpen");
    void *kread  = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelRead");
    void *kwrite = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelWrite");
    void *kclose = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelClose");
    void *klseek = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelLseek");

    s32 log_fd = ext->log_fd;
    static u8 log_sa_copy[16];
    for (int i = 0; i < 16; i++) log_sa_copy[i] = ext->log_addr[i];

    /* G5: byte-exact flexible memory at ENTRY -- before this image maps anything
       of its own (the boot RW region above is the shell's to reclaim). Every
       later FLEX line in this image is a delta from this number. */
    void *flexfn = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelAvailableFlexibleMemorySize");
    s64 flex_entry = lpf_avail(G, flexfn);
    bmsg(G, sendto, log_fd, log_sa_copy, "FLEX ENTRY (hex bytes, before the arena):", (u64)flex_entry);

    void *arena = (void *)NC(G, mmap, 0, GUIREV2_ARENA_SIZE, 3, 0x1002, (u64)-1, 0);
    if ((s64)arena == -1) { bmsg(G, sendto, log_fd, log_sa_copy, "LUAport GUIREV2: FATAL arena mmap, status", (u64)(s64)GUIREV2_ST_NO_ARENA); ext->status = GUIREV2_ST_NO_ARENA; return; }
    bmsg(G, sendto, log_fd, log_sa_copy, "LUAport GUIREV2: arena at", (u64)arena);
    s64 flex_arena = lpf_avail(G, flexfn);
    s64 flex_init_done = -1;

    struct shim_ps5 ps5;
    ps5.gadget = G; ps5.open = kopen; ps5.read = kread; ps5.write = kwrite; ps5.close = kclose; ps5.lseek = klseek;
    ps5.mkdir = 0; ps5.sendto = sendto; ps5.gettimeofday = gettod; ps5.log_fd = log_fd; ps5.log_sa = log_sa_copy;
    shim_init(&ps5, arena, GUIREV2_ARENA_SIZE);
    ext->step = 3;
    printf("BUILD: guirev2 REV3.16g5b usb_mount=%d (G4 one-port audio + G5 flexible-memory lifecycle: byte-exact FLEX probes, worker threads joined, flush label fix, record-gated auto-cycle harness; G5b Option A: default_thread_stack probe removed) 2026-11-11\n", GUIREV2_USB_MOUNT_ENABLE);
    printf("FLEX ENTRY: avail %ld B before the arena; %ld B after the 1 MiB arena (arena cost %ld B)\n",
           (long)flex_entry, (long)flex_arena, (long)lpf_delta(flex_entry, flex_arena));
    /* REV3.16g5b: default_thread_stack() probe removed -- crashed on FW 7.61 at this
       point (G5a run 2 verdict §6 Option A). Per-entry thread-stack cost is now read
       off SHELL FLEX NPRE fe -> NPOST fe deltas for every cycle. */
    {   /* REV3.14g1: the shell's launch block, if this entry came from the launch shell */
        struct lpl_block *b = (struct lpl_block *)ext->dbg[0];
        g_lpl = lpl_frame_ok(b) ? b : 0;
        if (g_lpl) printf("PLAY: launch block present (shell flags 0x%x, launches %u, last consumer status %d, last session result %d, %u frames)\n",
                          (unsigned)g_lpl->shell_flags, (unsigned)g_lpl->launches, g_lpl->res_ext_status, g_lpl->res_session, (unsigned)g_lpl->res_frames);
        else       printf("PLAY: no launch block -- started by the single-image launcher; Play is unavailable in this session\n");
        g_killapp_ok = g_lpl && (g_lpl->shell_flags & LPL_SF_KILLAPP);
        printf("BUILD: UI polish %s -- exit destinations: Exit LUAp0rt (host application, FE_EXIT), Exit to PS5 Home %s\n", GUIREV2_UI_BUILD_TAG,
               g_killapp_ok ? "AVAILABLE (shell reports killApp; called once by the shell after this image has shut down)" : "UNAVAILABLE (the launch shell reports no killApp in this environment)");
    }

    int rc = plat_video_init(G, D, eboot_base, ext);
    if (rc != PLAT_VID_OK) { ext->status = rc; ext->step = 10; return; }
    ext->step = 4;
    plat_time_init(G, D);
    ext->step = 5;
    printf("PERF: vsync_paced=%d\n", plat_video_is_vsync_paced());

    s32 user_id = (s32)ext->dbg[3];
    plat_pad_init(G, D, user_id);
    ext->step = 6;
    {   /* UI-09: the active user's name for the header. Same module-load pattern as the pad (libScePad.sprx).
           sceUserServiceGetUserName returns the user's system name -- for a PSN-linked account this is the
           name the console shows for that user; no network and no account access are involved. Any failure
           leaves "Player". */
        char raw[64]; for (int i = 0; i < 64; i++) raw[i] = 0;
        s32 urc = -1, uh = -1;
        void *load_mod = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelLoadStartModule");
        if (load_mod && user_id != 0 && user_id != -1) uh = (s32)NC(G, load_mod, (u64)"libSceUserService.sprx", 0, 0, 0, 0, 0);
        void *getname = uh >= 0 ? SYM(G, D, uh, "sceUserServiceGetUserName") : 0;
        if (getname) urc = (s32)NC(G, getname, (u64)(s64)user_id, (u64)raw, 63, 0, 0, 0);
        g_user_real = ui_user_label(urc == 0 ? raw : 0, 63, g_user_label, sizeof g_user_label);
        printf("USER: user id %d, libSceUserService handle 0x%08x, GetUserName %s -> 0x%08x; header shows \"%s\" (%s)\n", (int)user_id, (unsigned)uh,
               getname ? "resolved" : "UNRESOLVED", (unsigned)urc, g_user_label, g_user_real ? "user name" : "fallback");
    }
    /* G4: ONE audio port per process. Adopt the session port the previous image
       left open (recorded in the launch block); open one only when there is no
       valid record. The ledger line below is what the hardware log is read by. */
    int a_rc = PLAT_AUD_ENOTOPEN;
    if (g_lpl && lpl_aud_valid(g_lpl)) {
        a_rc = plat_audio_adopt(G, D, g_lpl->aud_handle);
        if (a_rc == PLAT_AUD_OK) g_lpl->aud_adopts++;
        else { printf("AUDIO: session port record (handle %d) not adoptable (rc %d) -- record dropped, opening a new port\n", g_lpl->aud_handle, a_rc); g_lpl->aud_magic = 0; }
    }
    if (a_rc != PLAT_AUD_OK) {
        a_rc = plat_audio_init(G, D);
        if (g_lpl) {
            g_lpl->aud_opens++;
            if (a_rc == PLAT_AUD_OK) { g_lpl->aud_magic = LPL_AUD_MAGIC; g_lpl->aud_handle = plat_audio_handle(); g_lpl->aud_owner = LPL_AUD_OWNER_FE; }
            else g_lpl->aud_open_fail++;
        }
    }
    if (g_lpl) printf("AUDIO LEDGER: handle %d (%s); session opens %u, open failures %u, adoptions %u, closes %u (last close rc 0x%08x)\n",
                      (int)plat_audio_handle(), plat_audio_is_adopted() ? "adopted" : a_rc == PLAT_AUD_OK ? "opened here" : "NONE",
                      (unsigned)g_lpl->aud_opens, (unsigned)g_lpl->aud_open_fail, (unsigned)g_lpl->aud_adopts, (unsigned)g_lpl->aud_closes, (unsigned)g_lpl->aud_last_close_rc);
    ext->step = 7;

    /* ---- REV3.11b: one direct-memory block for packs + render buffers ---- */
    u32 *shadow = 0, *bgcache = 0;
    {
        u64 t0 = plat_time_us();
        int ok = dmem_init(G, D, GUIREV2_DMEM_BYTES);
        printf("DMEM: init %s in %lu us\n", ok ? "OK" : "FAILED", (unsigned long)(plat_time_us() - t0));
        if (ok) {
            assets_set_allocator(dmem_alloc);
            shadow  = (u32 *)dmem_alloc(GUIREV2_SHADOW_BYTES);
            bgcache = (u32 *)dmem_alloc(GUIREV2_SHADOW_BYTES);
            g_fx_row = (u32 *)dmem_alloc((u64)SCR_W * 2u * 4u);                     /* C4R2/C4R3: two 7.5 KB scratch rows (plate row + output row) */
            lfx_set_halo_buffer(dmem_alloc(LFX_HALO_BYTES));                         /* C4R2: 70 KB for the logo's pre-blurred halo (baked with the plate) */
            /* prove on hardware that the block is CPU-cached: sum 1 MiB from it
             * and from the (flexible, cached) arena; both should take ~0.1 ms */
            volatile u64 sink = 0; const u64 *p = (const u64 *)shadow, *q = (const u64 *)arena;
            u64 t1 = plat_time_us();
            for (u32 i = 0; i < (1u << 17); i++) { sink += p[i]; }
            u64 t2 = plat_time_us();
            for (u32 i = 0; i < (1u << 17); i++) { sink += q[i]; }
            u64 t3 = plat_time_us();
            printf("DMEM: read bench 1 MiB: direct %lu us, flexible arena %lu us (cached if both are small)\n", (unsigned long)(t2 - t1), (unsigned long)(t3 - t2));
        }
        if (!shadow) {
            shadow = (u32 *)NC(G, mmap, 0, GUIREV2_SHADOW_BYTES, 3, 0x1002, (u64)-1, 0);
            if ((s64)shadow == -1 || !shadow) { shadow = 0; printf("PERF: shadow mmap FAILED -- rendering direct to framebuffer\n"); }
            else printf("PERF: shadow buffer at %p (%lu bytes, flexible cached RAM)\n", (void *)shadow, (unsigned long)GUIREV2_SHADOW_BYTES);
        } else printf("PERF: shadow buffer at %p (%lu bytes, direct cached RAM)\n", (void *)shadow, (unsigned long)GUIREV2_SHADOW_BYTES);
        if (!bgcache) {
            bgcache = (u32 *)NC(G, mmap, 0, GUIREV2_SHADOW_BYTES, 3, 0x1002, (u64)-1, 0);
            if ((s64)bgcache == -1 || !bgcache) { bgcache = 0; printf("PERF: bgcache mmap FAILED -- gradient per frame\n"); }
        }
    }

    /* REV3.20 USB_STAGE1 + USB_STAGE2a: USB mount lifted above EVERY pack
     * loader (assets + artwork) so luaport_storage_usb_root() is non-NULL
     * when the USB-first branches run. The library scan further below still
     * consumes the same mount via g_lib_meta[] roots. Failure here leaves
     * /temp0 behavior unchanged. */
#if GUIREV2_USB_MOUNT_ENABLE
    printf("LUAp0rt USB v5: renamed mount and reusable ROM access; hardware test pending\n");
    int usb_rc = luaport_storage_mount_once(G, D);
    printf("USB: mount attempt %s\n", usb_rc == 0 ? "OK" : "FAILED (internal fallback active)");
    if (usb_rc == 0) usbmount_read_probe(G, D);
#else
    printf("USB: mounting disabled in this build (set USB_ROM_MOUNT=1 for USB hardware test)\n");
#endif

    /* USB_STAGE3_WRITEPROBE: one-shot diagnostic write-capability probe.
     *
     * Runs AT MOST ONCE per frontend startup, immediately after the USB
     * mount. Compile-time gate GUIREV2_USB_WRITE_PROBE (default 1 in this
     * candidate) lets a future build disable the probe once USB-write
     * capability is hardware-qualified and the launch block flag can be
     * trusted from a past boot. The probe only ever creates, reads and
     * unlinks ONE file under /luaport_usb/.luaport_write_probe_<nonce>;
     * it does not touch saves, BIOS, ROMs, artwork, config, GUI.exe, or
     * anything the consumer reads. See rom_storage.c for the full safety
     * contract (create-exclusive open, exact-byte-count verification,
     * fsync, read-back compare, unlink proving reversibility). */
#if GUIREV2_USB_WRITE_PROBE
    {
        /* Build a nonce from gettimeofday (seconds + microseconds) with a
         * boot-constant salt so a repeat boot within one second still gets
         * a distinct probe filename. If gettimeofday is unavailable we
         * fall back to the arena pointer, which is already unique per boot. */
        struct { s64 sec; s64 usec; } tv = {0, 0};
        u64 nonce = (u64)(unsigned long)arena ^ 0xA3B5C7D9E1F30507ULL;
        if (gettod) {
            if ((s32)NC(G, gettod, (u64)&tv, 0, 0, 0, 0, 0) == 0) {
                nonce ^= ((u64)tv.sec << 20) ^ (u64)tv.usec;
            }
        }
        unsigned int fsf = luaport_usb_write_probe(G, D, nonce);
        if (g_lpl) g_lpl->fs_flags = fsf;
        if (fsf & LPL_FS_F_USB_WRITABLE) {
            printf("USB WRITEPROBE: WRITABLE (bits=0x%x, 32 B create+write+fsync+readback+unlink OK)\n", fsf);
        } else if (fsf & LPL_FS_F_USB_PROBE_SKIP) {
            printf("USB WRITEPROBE: skipped (bits=0x%x; no mount or syscall resolve failed)\n", fsf);
        } else {
            const char *why =
                (fsf & LPL_FS_F_USB_PROBE_FAIL_EEXIST)  ? "collision (file already existed)" :
                (fsf & LPL_FS_F_USB_PROBE_FAIL_OPEN)    ? "open/create refused (EROFS/EACCES/ENOSPC/etc.)" :
                (fsf & LPL_FS_F_USB_PROBE_FAIL_WRITE)   ? "short write or write error" :
                (fsf & LPL_FS_F_USB_PROBE_FAIL_FSYNC)   ? "fsync failed" :
                (fsf & LPL_FS_F_USB_PROBE_FAIL_READ)    ? "reopen/read failed" :
                (fsf & LPL_FS_F_USB_PROBE_FAIL_CMP)     ? "readback mismatch" :
                (fsf & LPL_FS_F_USB_PROBE_FAIL_UNLINK)  ? "write ok, unlink failed (not writable without reversibility)" :
                                                          "unknown refusal";
            printf("USB WRITEPROBE: NOT WRITABLE (bits=0x%x; %s)\n", fsf, why);
        }
    }
#else
    if (g_lpl) g_lpl->fs_flags = 0u;
    printf("USB WRITEPROBE: disabled in this build (GUIREV2_USB_WRITE_PROBE=0)\n");
#endif

    /* USB_SAVES_STAGE1: disposable save-pipeline self-test.
     *
     * OFF by default (GUIREV2_USB_SAVES_SELFTEST=0). The compile-time
     * gate is the only way this call executes; the operator enables it
     * explicitly for a bounded hardware fixture against
     *   /luaport_usb/saves/_selftest/<nonce_hex>/disposable.bin
     * The reserved `_selftest` system label is refused by the public
     * save validator, so no real adapter path can collide with it. The
     * self-test writes a 4 KiB deterministic pattern, readback-verifies,
     * backs up itself if a prior run left a file, commits a fresh final,
     * readback-verifies the final, and unlinks all three temporary
     * files. No real saves / BIOS / ROMs / artwork are touched. */
#if GUIREV2_USB_SAVES_SELFTEST
    {
        unsigned char save_scratch[LUAPORT_SAVE_SCRATCH_MIN];
        luaport_save_result_t sres = {0};
        u64 snonce = (u64)(unsigned long)arena ^ 0x1D2E3F4051627384ULL;
        if (gettod) {
            struct { s64 sec; s64 usec; } tvv = {0, 0};
            if ((s32)NC(G, gettod, (u64)&tvv, 0, 0, 0, 0, 0) == 0) {
                snonce ^= ((u64)tvv.sec << 20) ^ (u64)tvv.usec;
            }
        }
        int srv = luaport_save_selftest(G, D, snonce,
                                        save_scratch, sizeof(save_scratch),
                                        &sres);
        /* Emit a single PASS / FAIL banner line that names every phase the
         * directive requires: write, fsync, readback, verification, cleanup.
         * PASS requires BOTH a verified round-trip (status == LPS_OK) AND a
         * clean unlink of every disposable file the selftest created. */
        /* STAGE2 FIX2: pull the per-stage mkdir diagnostic. Always
         * valid: stage == -1 means no mkdir was attempted (the save
         * pipeline bailed before it got that far). */
        const char *mkd_path = "";
        s32 mkd_rc = 0;
        int mkd_stage = -1, mkd_outcome = 0;
        luaport_save_last_mkdir_diag(&mkd_path, &mkd_rc, &mkd_stage, &mkd_outcome);
        const char *mkd_out_name =
            mkd_outcome == 1 ? "created" :
            mkd_outcome == 2 ? "already_existed" :
            mkd_stage   < 0  ? "none" : "refused";
        /* STAGE2 FIX3: commit-sentinel deep-verify outcome from the
         * preflight pass. If the sentinel was absent entirely (normal
         * first-ever boot), outcome == LPS_COMMIT_VERIFY_NONE and the
         * reported/measured fields are 0. */
        int cv_out = LPS_COMMIT_VERIFY_NONE;
        u32 cv_r_sz = 0, cv_r_fnv = 0, cv_m_sz = 0, cv_m_fnv = 0;
        luaport_save_last_commit_verify(&cv_out, &cv_r_sz, &cv_r_fnv, &cv_m_sz, &cv_m_fnv);
        const char *cv_name =
            cv_out == LPS_COMMIT_VERIFY_OK           ? "ok" :
            cv_out == LPS_COMMIT_VERIFY_NONE         ? "none" :
            cv_out == LPS_COMMIT_VERIFY_FAIL_READ    ? "fail_read" :
            cv_out == LPS_COMMIT_VERIFY_FAIL_MAGIC   ? "fail_magic" :
            cv_out == LPS_COMMIT_VERIFY_FAIL_SIZE    ? "fail_size" :
            cv_out == LPS_COMMIT_VERIFY_FAIL_FNV     ? "fail_fnv" :
            cv_out == LPS_COMMIT_VERIFY_FAIL_NOFINAL ? "fail_nofinal" : "unknown";
        if (srv == LPS_OK && sres.cleanup_status == 0) {
            printf("USB SAVES SELFTEST: PASS  cycles=%u wrote=%u fnv=0x%08x cleanup=OK backup=%d prior=%d retired=%d recovered=%d mkdir=(stage=%d rc=%d out=%s path=%s) verify=(out=%s rep=%u/0x%08x meas=%u/0x%08x) path=%s\n",
                   sres.cycles_written,
                   sres.committed_bytes, sres.verified_fnv32,
                   sres.backup_created, sres.previous_final_existed,
                   sres.prior_bak_retired, sres.recovered_from_backup,
                   mkd_stage, (int)mkd_rc, mkd_out_name, mkd_path,
                   cv_name, cv_r_sz, cv_r_fnv, cv_m_sz, cv_m_fnv,
                   sres.final_path);
        } else if (srv == LPS_OK) {
            printf("USB SAVES SELFTEST: FAIL  cycles=%u wrote=%u fnv=0x%08x cleanup=FAIL (status=%d) backup=%d prior=%d retired=%d recovered=%d mkdir=(stage=%d rc=%d out=%s path=%s) verify=(out=%s rep=%u/0x%08x meas=%u/0x%08x) path=%s bak=%s\n",
                   sres.cycles_written,
                   sres.committed_bytes, sres.verified_fnv32,
                   sres.cleanup_status,
                   sres.backup_created, sres.previous_final_existed,
                   sres.prior_bak_retired, sres.recovered_from_backup,
                   mkd_stage, (int)mkd_rc, mkd_out_name, mkd_path,
                   cv_name, cv_r_sz, cv_r_fnv, cv_m_sz, cv_m_fnv,
                   sres.final_path, sres.backup_path);
        } else {
            printf("USB SAVES SELFTEST: FAIL  status=%d cycles=%u cleanup=n/a backup=%d prior=%d retired=%d recovered=%d mkdir=(stage=%d rc=%d out=%s path=%s) verify=(out=%s rep=%u/0x%08x meas=%u/0x%08x) final=%s staging=%s backup=%s\n",
                   srv, sres.cycles_written,
                   sres.backup_created, sres.previous_final_existed,
                   sres.prior_bak_retired, sres.recovered_from_backup,
                   mkd_stage, (int)mkd_rc, mkd_out_name, mkd_path,
                   cv_name, cv_r_sz, cv_r_fnv, cv_m_sz, cv_m_fnv,
                   sres.final_path, sres.staging_path, sres.backup_path);
        }
    }
#else
    printf("USB SAVES SELFTEST: disabled in this build (GUIREV2_USB_SAVES_SELFTEST=0)\n");
#endif

    /* USB_SAVES_STAGE3_RECOVERY: disposable interrupted-save recovery
     * selftest. OFF by default. When on, runs 4 interrupted-commit
     * scenarios against a disposable _selftest subtree, asserts byte-
     * exact restoration of the LAST VERIFIED generation via FNV match,
     * verifies the new .ok sentinel post-recovery, and checks that a
     * second recover() call is idempotent. Never touches real saves. */
#if GUIREV2_USB_SAVES_RECOVERY_SELFTEST
    {
        unsigned char rec_scratch[LUAPORT_SAVE_SCRATCH_MIN];
        luaport_save_recovery_selftest_t rres = {0};
        u64 rnonce = (u64)(unsigned long)arena ^ 0x523E7A91C033ABDFULL;
        if (gettod) {
            struct { s64 sec; s64 usec; } tvv2 = {0, 0};
            if ((s32)NC(G, gettod, (u64)&tvv2, 0, 0, 0, 0, 0) == 0) {
                rnonce ^= ((u64)tvv2.sec << 24) ^ (u64)tvv2.usec;
            }
        }
        int rrv = luaport_save_selftest_recovery(G, D, rnonce,
                                                 rec_scratch, sizeof(rec_scratch),
                                                 &rres);
        /* Single-line banner. Lists per-scenario status / restored FNV /
         * verify outcome / idempotency, plus cleanup. */
        if (rrv == LPS_OK) {
            printf("USB SAVES RECOVERY: PASS  scenarios=%u/%u"
                   " st=[%d,%d,%d,%d]"
                   " rest=[%u/0x%08x,%u/0x%08x,%u/0x%08x,%u/0x%08x]"
                   " exp=[0x%08x,0x%08x,0x%08x,0x%08x]"
                   " verify=[%d,%d,%d,%d]"
                   " idem=[%d,%d,%d,%d]"
                   " cleanup=%s path=%s\n",
                   rres.scenarios_pass, rres.scenarios_run,
                   rres.scenario_status[0], rres.scenario_status[1],
                   rres.scenario_status[2], rres.scenario_status[3],
                   rres.scenario_restored_size[0], rres.scenario_restored_fnv[0],
                   rres.scenario_restored_size[1], rres.scenario_restored_fnv[1],
                   rres.scenario_restored_size[2], rres.scenario_restored_fnv[2],
                   rres.scenario_restored_size[3], rres.scenario_restored_fnv[3],
                   rres.scenario_expected_fnv[0], rres.scenario_expected_fnv[1],
                   rres.scenario_expected_fnv[2], rres.scenario_expected_fnv[3],
                   rres.scenario_verify_outcome[0], rres.scenario_verify_outcome[1],
                   rres.scenario_verify_outcome[2], rres.scenario_verify_outcome[3],
                   rres.scenario_idempotent[0], rres.scenario_idempotent[1],
                   rres.scenario_idempotent[2], rres.scenario_idempotent[3],
                   (rres.cleanup_status == 0) ? "OK" : "FAIL",
                   rres.final_path);
        } else {
            printf("USB SAVES RECOVERY: FAIL  status=%d scenarios=%u/%u"
                   " st=[%d,%d,%d,%d]"
                   " rest=[%u/0x%08x,%u/0x%08x,%u/0x%08x,%u/0x%08x]"
                   " exp=[0x%08x,0x%08x,0x%08x,0x%08x]"
                   " verify=[%d,%d,%d,%d]"
                   " idem=[%d,%d,%d,%d]"
                   " cleanup=%s path=%s\n",
                   rrv,
                   rres.scenarios_pass, rres.scenarios_run,
                   rres.scenario_status[0], rres.scenario_status[1],
                   rres.scenario_status[2], rres.scenario_status[3],
                   rres.scenario_restored_size[0], rres.scenario_restored_fnv[0],
                   rres.scenario_restored_size[1], rres.scenario_restored_fnv[1],
                   rres.scenario_restored_size[2], rres.scenario_restored_fnv[2],
                   rres.scenario_restored_size[3], rres.scenario_restored_fnv[3],
                   rres.scenario_expected_fnv[0], rres.scenario_expected_fnv[1],
                   rres.scenario_expected_fnv[2], rres.scenario_expected_fnv[3],
                   rres.scenario_verify_outcome[0], rres.scenario_verify_outcome[1],
                   rres.scenario_verify_outcome[2], rres.scenario_verify_outcome[3],
                   rres.scenario_idempotent[0], rres.scenario_idempotent[1],
                   rres.scenario_idempotent[2], rres.scenario_idempotent[3],
                   (rres.cleanup_status == 0) ? "OK" : "FAIL",
                   rres.final_path);
        }
    }
#else
    printf("USB SAVES RECOVERY: disabled in this build (GUIREV2_USB_SAVES_RECOVERY_SELFTEST=0)\n");
#endif

    /* Universal save integration PHASE 1: read-only GBA save inventory
     * + USB-mirror compatibility diagnostic. Enumerates existing
     * /savedata0/gba/*.sav + *.hdr via O_RDONLY + getdents (NO plat_
     * savedata_begin_write), cross-checks against the universal USB
     * mirror at /luaport_usb/saves/gba/<frontend-id>/battery.sav, and
     * emits a single banner with counts + per-row source-selection
     * state. Missing savedata reports UNAVAILABLE / SKIPPED, not
     * corruption. Missing USB mirrors are the expected initial state
     * (LPGI_STATE_SV0_ONLY) and are not failures. */
#if GUIREV2_GBA_SAVE_INVENTORY
    {
        unsigned char inv_scratch[LUAPORT_SAVE_SCRATCH_MIN];
        /* The result struct is large (~4 KiB with the entries array);
         * put it in .bss via a static so we do not inflate the main
         * stack frame. Safe because only this probe reads/writes it. */
        static luaport_gba_save_inventory_t s_inv;
        int irc = luaport_gba_save_inventory(G, D,
                                             inv_scratch, sizeof(inv_scratch),
                                             &s_inv);
        /* Pick a human-readable header for the sv0 side. */
        const char *sv0_tag =
            !s_inv.sv0_available       ? "UNAVAILABLE" :
            !s_inv.getdents_available  ? "READABLE-NOGETDENTS" :
                                         "READABLE";
        if (irc == LPGI_OK || irc == LPGI_UNAVAILABLE) {
            printf("GBA SAVE INVENTORY: %s"
                   " sv0=%s(rc=%d) sv0_sav=%u sv0_hdr=%u usb_sav=%u"
                   " match=%u diff=%u sv0only=%u usbonly=%u"
                   " entries=%u/%u truncated=%d"
                   " sv0_bytes=%u usb_bytes=%u"
                   " getdents=(calls=%u bytes=%u)"
                   " read=(sav_ok=%u sav_fail=%u hdr_ok=%u hdr_fail=%u)\n",
                   (irc == LPGI_OK) ? "PASS" : "SKIPPED",
                   sv0_tag, (int)s_inv.sv0_open_rc,
                   s_inv.sv0_sav_count, s_inv.sv0_hdr_count, s_inv.usb_sav_count,
                   s_inv.match_count, s_inv.diff_count,
                   s_inv.sv0only_count, s_inv.usbonly_count,
                   s_inv.entry_count, (u32)LPGI_MAX_ENTRIES, s_inv.truncated,
                   s_inv.sv0_bytes_total, s_inv.usb_bytes_total,
                   s_inv.getdents_calls, s_inv.getdents_bytes_total,
                   s_inv.sv0_sav_read_ok, s_inv.sv0_sav_read_fail,
                   s_inv.sv0_hdr_read_ok, s_inv.sv0_hdr_read_fail);
            /* Per-entry detail: print up to the first 8 rows (fits one
             * UDP frame for 13-char IDs). */
            u32 to_print = s_inv.entry_count;
            if (to_print > 8u) to_print = 8u;
            for (u32 i = 0; i < to_print; i++) {
                const char *st =
                    s_inv.entries[i].state == LPGI_STATE_MATCH        ? "match" :
                    s_inv.entries[i].state == LPGI_STATE_DIFF         ? "diff"  :
                    s_inv.entries[i].state == LPGI_STATE_SV0_ONLY     ? "sv0only" :
                    s_inv.entries[i].state == LPGI_STATE_USB_ONLY     ? "usbonly" :
                    s_inv.entries[i].state == LPGI_STATE_SV0_HDR_ONLY ? "sv0hdronly" :
                                                                        "unknown";
                printf("GBA SAVE INVENTORY: row[%u] id=%.16s uid=%.16s"
                       " sv0=%u/0x%08x hdr=%d/0x%08x usb=%u/0x%08x"
                       " disc=(sav=%d hdr=%d) rok=(sav=%d hdr=%d) state=%s\n",
                       i,
                       s_inv.entries[i].gba_id, s_inv.entries[i].universal_id,
                       s_inv.entries[i].sv0_bytes, s_inv.entries[i].sv0_fnv32,
                       s_inv.entries[i].sv0_hdr_present,
                       s_inv.entries[i].sv0_hdr_fnv32,
                       s_inv.entries[i].usb_bytes, s_inv.entries[i].usb_fnv32,
                       s_inv.entries[i].sv0_sav_discovered,
                       s_inv.entries[i].sv0_hdr_discovered,
                       s_inv.entries[i].sv0_sav_read_ok,
                       s_inv.entries[i].sv0_hdr_read_ok,
                       st);
            }
        } else {
            printf("GBA SAVE INVENTORY: FAIL rc=%d sv0=%s(open_rc=%d) sv0_sav=%u usb_sav=%u\n",
                   irc, sv0_tag, (int)s_inv.sv0_open_rc,
                   s_inv.sv0_sav_count, s_inv.usb_sav_count);
        }
#if GUIREV2_GBA_SAVE_SESSION_LIVE
        /* PHASE 3B0 live observer: copy this frontend's Phase-1
         * inventory into the file-scope backing store so BOTH the arm
         * site (before LPL_ACT_LAUNCH) and the observe site (on
         * LPL_SF_RETURNED) can reach it without re-running the probe. */
        if (irc == LPGI_OK) {
            const unsigned char *src = (const unsigned char *)&s_inv;
            unsigned char *dst = (unsigned char *)&g_live_inv;
            for (unsigned int bi = 0; bi < sizeof(s_inv); bi++) dst[bi] = src[bi];
            g_live_inv_valid = 1;
        }
/* PRC1 G1 BEGIN GBA first save: no /savedata0/gba yet = an empty before-inventory the observer may arm with */
#if GUIREV2_G1_GBA_FIRST_SAVE
        /* The console has never stored a GBA save, so /savedata0/gba does not exist ("no such file": 0x80020002 on the
         * console, -2 as a BSD errno). That is a known empty before-state, not a failure -- the game's first save then
         * classifies NEW at the return. Any other error leaves the observer unarmed (fail-closed). g_live_inv_valid is not
         * set, so every return-side use of this entry's inventory is exactly as before. */
        else if (irc == LPGI_UNAVAILABLE && !s_inv.sv0_available &&
                 (s_inv.sv0_open_rc == (s32)0x80020002 || s_inv.sv0_open_rc == -2)) {
            const unsigned char *src = (const unsigned char *)&s_inv;
            unsigned char *dst = (unsigned char *)&g_live_inv;
            for (unsigned int bi = 0; bi < sizeof(s_inv); bi++) dst[bi] = src[bi];
            g_live_inv_absent = 1;
            printf("GBA SAVE INVENTORY: no /savedata0/gba yet (rc=0x%08x) -- an empty before-inventory; the GBA observer can arm (G1)\n",
                   (unsigned)s_inv.sv0_open_rc);
        }
#endif
/* PRC1 G1 END */
#endif
    }
#else
    printf("GBA SAVE INVENTORY: disabled in this build (GUIREV2_GBA_SAVE_INVENTORY=0)\n");
#endif

    /* Universal save integration PHASE 2: disposable pair-aware mirror
     * selftest. Runs the seven-scenario (battery.sav, battery.hdr) pair
     * lifecycle (write vA pair / write vB pair rotation / pair readback /
     * recover each half from stale .ok / idempotent / cleanup) against a
     * disposable /luaport_usb/saves/_mirror_selftest/<gid>/ subtree. Real
     * saves are off-limits by construction (the reserved _mirror_selftest
     * system label is refused by the public save validator; this selftest
     * reaches it via the internal save_write_raw / save_recover_raw
     * forced-system shims). */
#if GUIREV2_GBA_SAVE_MIRROR_SELFTEST
    {
        unsigned char mir_scratch[LUAPORT_SAVE_SCRATCH_MIN];
        static luaport_save_mirror_selftest_t s_mir;
        u64 mnonce = (u64)(unsigned long)arena ^ 0x6E1A9C71F032D81BULL;
        if (gettod) {
            struct { s64 sec; s64 usec; } tvv3 = {0, 0};
            if ((s32)NC(G, gettod, (u64)&tvv3, 0, 0, 0, 0, 0) == 0) {
                mnonce ^= ((u64)tvv3.sec << 17) ^ (u64)tvv3.usec;
            }
        }
        int mrv = luaport_save_selftest_mirror(G, D, mnonce,
                                               mir_scratch, sizeof(mir_scratch),
                                               &s_mir);
        if (mrv == LPS_OK) {
            printf("GBA SAVE MIRROR: PASS scenarios=%u/%u"
                   " st=[%d,%d,%d,%d,%d,%d,%d]"
                   " vA=(sav=%u/0x%08x hdr=%u/0x%08x)"
                   " vB=(sav=%u/0x%08x hdr=%u/0x%08x)"
                   " read=(sav=%u/0x%08x hdr=%u/0x%08x pair_valid=%d)"
                   " restored=(sav=%u/0x%08x hdr=%u/0x%08x verify=[%d,%d])"
                   " idem=(sav=%d hdr=%d)"
                   " cleanup=%s sav=%s hdr=%s\n",
                   s_mir.scenarios_pass, s_mir.scenarios_run,
                   s_mir.scenario_status[0], s_mir.scenario_status[1],
                   s_mir.scenario_status[2], s_mir.scenario_status[3],
                   s_mir.scenario_status[4], s_mir.scenario_status[5],
                   s_mir.scenario_status[6],
                   s_mir.vA_sav_bytes, s_mir.vA_sav_fnv32,
                   s_mir.vA_hdr_bytes, s_mir.vA_hdr_fnv32,
                   s_mir.vB_sav_bytes, s_mir.vB_sav_fnv32,
                   s_mir.vB_hdr_bytes, s_mir.vB_hdr_fnv32,
                   s_mir.read_sav_bytes, s_mir.read_sav_fnv32,
                   s_mir.read_hdr_bytes, s_mir.read_hdr_fnv32,
                   s_mir.pair_valid_s3,
                   s_mir.restored_sav_bytes, s_mir.restored_sav_fnv32,
                   s_mir.restored_hdr_bytes, s_mir.restored_hdr_fnv32,
                   s_mir.verify_sav_outcome, s_mir.verify_hdr_outcome,
                   s_mir.idempotent_sav, s_mir.idempotent_hdr,
                   (s_mir.cleanup_status == 0) ? "OK" : "FAIL",
                   s_mir.sav_path, s_mir.hdr_path);
        } else {
            printf("GBA SAVE MIRROR: FAIL status=%d scenarios=%u/%u"
                   " st=[%d,%d,%d,%d,%d,%d,%d]"
                   " vA=(sav=%u/0x%08x hdr=%u/0x%08x)"
                   " vB=(sav=%u/0x%08x hdr=%u/0x%08x)"
                   " read=(sav=%u/0x%08x hdr=%u/0x%08x pair_valid=%d)"
                   " restored=(sav=%u/0x%08x hdr=%u/0x%08x verify=[%d,%d])"
                   " idem=(sav=%d hdr=%d)"
                   " cleanup=%s sav=%s hdr=%s\n",
                   mrv, s_mir.scenarios_pass, s_mir.scenarios_run,
                   s_mir.scenario_status[0], s_mir.scenario_status[1],
                   s_mir.scenario_status[2], s_mir.scenario_status[3],
                   s_mir.scenario_status[4], s_mir.scenario_status[5],
                   s_mir.scenario_status[6],
                   s_mir.vA_sav_bytes, s_mir.vA_sav_fnv32,
                   s_mir.vA_hdr_bytes, s_mir.vA_hdr_fnv32,
                   s_mir.vB_sav_bytes, s_mir.vB_sav_fnv32,
                   s_mir.vB_hdr_bytes, s_mir.vB_hdr_fnv32,
                   s_mir.read_sav_bytes, s_mir.read_sav_fnv32,
                   s_mir.read_hdr_bytes, s_mir.read_hdr_fnv32,
                   s_mir.pair_valid_s3,
                   s_mir.restored_sav_bytes, s_mir.restored_sav_fnv32,
                   s_mir.restored_hdr_bytes, s_mir.restored_hdr_fnv32,
                   s_mir.verify_sav_outcome, s_mir.verify_hdr_outcome,
                   s_mir.idempotent_sav, s_mir.idempotent_hdr,
                   (s_mir.cleanup_status == 0) ? "OK" : "FAIL",
                   s_mir.sav_path, s_mir.hdr_path);
        }
    }
#else
    printf("GBA SAVE MIRROR: disabled in this build (GUIREV2_GBA_SAVE_MIRROR_SELFTEST=0)\n");
#endif

    /* Universal save integration PHASE 3A: post-session trigger
     * classifier selftest. Pure-RAM diff over two synthetic Phase-1
     * inventories; verifies every classification arm (UNCHANGED,
     * COMMITTED, PARTIAL_SAV_ONLY, PARTIAL_HDR_ONLY, NEW, REMOVED, and
     * the CRASHED reclassification when res_flags=0). No file I/O, no
     * USB mount prerequisite. */
#if GUIREV2_GBA_SAVE_SESSION_SELFTEST
    {
        luaport_gba_save_session_selftest_t sst = {0};
        u64 sstnonce = (u64)(unsigned long)arena ^ 0x3A91E0B7F4D20C85ULL;
        int sstrc = luaport_gba_save_session_selftest(sstnonce, &sst);
        if (sstrc == LPGS_OK) {
            printf("GBA SAVE SESSION: PASS asserts=%u/%u"
                   " success=(unchanged=%u committed=%u partial_sav=%u partial_hdr=%u new=%u removed=%u crashed=%u)"
                   " crash=(unchanged=%u committed=%u partial_sav=%u partial_hdr=%u new=%u removed=%u crashed=%u)\n",
                   sst.assertions_pass, sst.assertions_total,
                   sst.s_unchanged, sst.s_committed, sst.s_partial_sav,
                   sst.s_partial_hdr, sst.s_new, sst.s_removed, sst.s_crashed,
                   sst.c_unchanged, sst.c_committed, sst.c_partial_sav,
                   sst.c_partial_hdr, sst.c_new, sst.c_removed, sst.c_crashed);
        } else {
            printf("GBA SAVE SESSION: FAIL rc=%d asserts=%u/%u"
                   " success=(unchanged=%u committed=%u partial_sav=%u partial_hdr=%u new=%u removed=%u crashed=%u)"
                   " crash=(unchanged=%u committed=%u partial_sav=%u partial_hdr=%u new=%u removed=%u crashed=%u)\n",
                   sstrc, sst.assertions_pass, sst.assertions_total,
                   sst.s_unchanged, sst.s_committed, sst.s_partial_sav,
                   sst.s_partial_hdr, sst.s_new, sst.s_removed, sst.s_crashed,
                   sst.c_unchanged, sst.c_committed, sst.c_partial_sav,
                   sst.c_partial_hdr, sst.c_new, sst.c_removed, sst.c_crashed);
        }
    }
#else
    printf("GBA SAVE SESSION: disabled in this build (GUIREV2_GBA_SAVE_SESSION_SELFTEST=0)\n");
#endif

    /* Universal save integration PHASE 3B0 SELFTEST: pure-RAM exercise
     * of every real-session observer verdict arm (UNCHANGED, CHANGED,
     * CHANGED_NO_WROTE, NOT_ARMED, INCONCLUSIVE, UNAVAILABLE, and the
     * "sav changed / hdr unchanged" case the directive warns against
     * auto-classifying as failure). Separate diagnostic from Phase 3A's
     * synthetic classifier selftest and from the live return-time
     * observation banner, per operator directive. */
#if GUIREV2_GBA_SAVE_SESSION_LIVE
    {
        luaport_gba_save_session_live_selftest_t slv = {0};
        u64 slvnonce = (u64)(unsigned long)arena ^ 0x7B3E4F91D28A0C6DULL;
        int slvrc = luaport_gba_save_session_live_selftest(slvnonce, &slv);
        if (slvrc == 0) {
            printf("GBA SAVE SESSION LIVE SELFTEST: PASS asserts=%u/%u"
                   " v=(unchanged=%u changed=%u changed_no_wrote=%u not_armed=%u inconclusive=%u unavailable=%u partial_hint=%u)\n",
                   slv.assertions_pass, slv.assertions_total,
                   slv.v_unchanged, slv.v_changed, slv.v_changed_no_wrote,
                   slv.v_not_armed, slv.v_inconclusive, slv.v_unavailable,
                   slv.v_partial_hint);
        } else {
            printf("GBA SAVE SESSION LIVE SELFTEST: FAIL rc=%d asserts=%u/%u"
                   " v=(unchanged=%u changed=%u changed_no_wrote=%u not_armed=%u inconclusive=%u unavailable=%u partial_hint=%u)\n",
                   slvrc, slv.assertions_pass, slv.assertions_total,
                   slv.v_unchanged, slv.v_changed, slv.v_changed_no_wrote,
                   slv.v_not_armed, slv.v_inconclusive, slv.v_unavailable,
                   slv.v_partial_hint);
        }
    }
#else
    printf("GBA SAVE SESSION LIVE SELFTEST: disabled in this build (GUIREV2_GBA_SAVE_SESSION_LIVE=0)\n");
#endif

    /* Universal save integration PHASE 3B1 SELFTEST: pure-RAM exercise
     * of the side-file format, header/body corruption detection, stale
     * digest rejection, per-entry classification, order invariance, and
     * NEW/REMOVED handling. No file I/O; prints alongside the Phase 3B0
     * selftest so operator banners cover both arms end-to-end. */
#if GUIREV2_GBA_SAVE_SESSION_PERSIST
    {
        u64 plnonce = (u64)(unsigned long)arena ^ 0x1E8B9A7D00557C2ULL;
        int plrc = luaport_save_session_persist_selftest(plnonce, &g_persist_selftest_result);
        const luaport_save_session_persist_selftest_t *s = &g_persist_selftest_result;
        if (plrc == 0) {
            printf("GBA SAVE SESSION PERSIST SELFTEST: PASS asserts=%u/%u"
                   " c=(hdr_rt=%u foot=%u body_cor=%u hdr_cor=%u stale=%u sys=%u ident=%u incon=%u order=%u new_removed=%u)\n",
                   s->assertions_pass, s->assertions_total,
                   s->c_header_roundtrip, s->c_footer_sentinel,
                   s->c_body_corruption, s->c_header_corruption,
                   s->c_stale_digest, s->c_system_mismatch,
                   s->c_identified_change, s->c_inconclusive_multi,
                   s->c_order_invariance, s->c_new_removed);
        } else {
            printf("GBA SAVE SESSION PERSIST SELFTEST: FAIL rc=%d asserts=%u/%u"
                   " c=(hdr_rt=%u foot=%u body_cor=%u hdr_cor=%u stale=%u sys=%u ident=%u incon=%u order=%u new_removed=%u)\n",
                   plrc, s->assertions_pass, s->assertions_total,
                   s->c_header_roundtrip, s->c_footer_sentinel,
                   s->c_body_corruption, s->c_header_corruption,
                   s->c_stale_digest, s->c_system_mismatch,
                   s->c_identified_change, s->c_inconclusive_multi,
                   s->c_order_invariance, s->c_new_removed);
        }
    }
#else
    printf("GBA SAVE SESSION PERSIST SELFTEST: disabled in this build (GUIREV2_GBA_SAVE_SESSION_PERSIST=0)\n");
#endif

    /* Universal save-mirror integration PHASE 3C0 SELFTEST: pure-RAM
     * exercise of the eligibility policy's ELIGIBLE path + 16 refusal
     * reasons. No file I/O; prints alongside the Phase 3B1 selftest so
     * operator banners cover the whole gate end-to-end. */
#if GUIREV2_GBA_SAVE_MIRROR_ELIGIBILITY
    {
        u64 menonce = (u64)(unsigned long)arena ^ 0xC0DEFACE3C0C0C0CULL;
        int merc = luaport_save_mirror_eligibility_selftest(menonce, &g_mirror_elig_selftest_result);
        const luaport_save_mirror_eligibility_selftest_t *s = &g_mirror_elig_selftest_result;
        if (merc == 0) {
            printf("SAVE MIRROR ELIGIBILITY SELFTEST: PASS asserts=%u/%u"
                   " c=(eligible=%u sav_only=%u hdr_only=%u hdr_miss=%u zero_fnv=%u"
                   " multi=%u wrong_id=%u stale=%u invalid=%u silent=%u trunc=%u"
                   " conflict=%u unstable=%u unchanged=%u new=%u removed=%u reval_fail=%u"
                   " hdr_deep=%u hdr_parse=%u hdr_len=%u hdr_fnv=%u)\n",
                   s->assertions_pass, s->assertions_total,
                   s->c_eligible_changed_both, s->c_refuse_sav_only, s->c_refuse_hdr_only,
                   s->c_refuse_hdr_missing, s->c_refuse_zero_fnv, s->c_refuse_multi_change,
                   s->c_refuse_wrong_identity, s->c_refuse_persist_stale, s->c_refuse_persist_invalid,
                   s->c_refuse_silent_return, s->c_refuse_truncated_inventory,
                   s->c_refuse_mirror_conflict, s->c_refuse_source_unstable,
                   s->c_refuse_class_unchanged, s->c_refuse_class_new,
                   s->c_refuse_class_removed, s->c_refuse_revalidate_fail,
                   s->c_refuse_hdr_deep_unavailable, s->c_refuse_hdr_parse_invalid,
                   s->c_refuse_hdr_length_mismatch, s->c_refuse_hdr_payload_mismatch);
            /* Phase 3C1: separate line so operators can grep ROM-identity
             * coverage independently; keeps the main line inside its
             * UDP-friendly length budget. */
            printf("SAVE MIRROR ELIGIBILITY SELFTEST ROM: rom_unavail=%u rom_mismatch=%u rom_eligible=%u\n",
                   s->c_refuse_rom_identity_unavailable,
                   s->c_refuse_rom_identity_mismatch,
                   s->c_eligible_rom_identity_match);
        } else {
            printf("SAVE MIRROR ELIGIBILITY SELFTEST: FAIL rc=%d asserts=%u/%u\n",
                   merc, s->assertions_pass, s->assertions_total);
        }
    }
#else
    printf("SAVE MIRROR ELIGIBILITY SELFTEST: disabled in this build (GUIREV2_GBA_SAVE_MIRROR_ELIGIBILITY=0)\n");
#endif

    /* Phase 3C2 universal save-pair publication selftest: 13 scenarios
     * under a nonce-based disposable fixture subtree. Writes synthetic
     * data only; cleans up every file the selftest creates. */
#if GUIREV2_GBA_SAVE_PAIR_SELFTEST
    {
        /* FIX1: mix the arena base (stable per boot) with plat_time_us()
         * (microsecond tick, strictly increasing across boots) so the
         * fixture subtree gets a FRESH nonce on every launch. Operator
         * HW run 2026-11-15 observed the same `0000deaf93f73c2b`
         * fixture path across two sequential boots because the old
         * derivation was `arena ^ constant` and `arena` is deterministic
         * on a fresh SWRR boot. A stale fixture from a crashed prior
         * run would not be detectable without this fix. A fixed fixture
         * name is NEVER proof of ownership. */
        u64 psnonce = ((u64)plat_time_us() * 0x9E3779B97F4A7C15ULL)
                    ^ (u64)(unsigned long)arena
                    ^ 0xDEADC0DE3C2BULL;
        int psrc = luaport_save_pair_publish_selftest(G, D, psnonce,
                                                      g_pair_selftest_scratch,
                                                      sizeof(g_pair_selftest_scratch),
                                                      &g_pair_selftest_result);
        const luaport_save_pair_selftest_t *s = &g_pair_selftest_result;
        if (psrc == LPSPP_OK) {
            printf("SAVE PAIR PUBLICATION: PASS scenarios=%u/%u real_mirror_enabled=0\n",
                   s->scenarios_pass, s->scenarios_run);
        } else {
            printf("SAVE PAIR PUBLICATION: FAIL rc=%d scenarios=%u/%u real_mirror_enabled=0\n",
                   psrc, s->scenarios_pass, s->scenarios_run);
        }
        printf("SAVE PAIR PUBLICATION DETAIL: s1=%u s2=%u s3=%u s4=%u s5=%u s6=%u s7=%u"
               " s8=%u s9=%u s10=%u s11=%u s12=%u s13=%u\n",
               s->s1_valid_publish, s->s2_interrupt_before_member0,
               s->s3_interrupt_after_member0, s->s4_interrupt_during_member1,
               s->s5_interrupt_after_members_before_manifest,
               s->s6_interrupt_during_manifest, s->s7_corrupted_manifest,
               s->s8_generation_mismatch, s->s9_corrupt_member0,
               s->s10_corrupt_member1, s->s11_identity_mismatch,
               s->s12_idempotent_validate, s->s13_cleanup);
        printf("SAVE PAIR PUBLICATION FIXTURE: prefix='%.160s' real_mirror_enabled=0\n",
               s->fixture_prefix);
    }
#else
    printf("SAVE PAIR PUBLICATION: disabled in this build (GUIREV2_GBA_SAVE_PAIR_SELFTEST=0) real_mirror_enabled=0\n");
#endif

    /* USB_STAGE2b: universal firmware/BIOS service -- diagnostic probe
     * of /luaport_usb/bios/gba/gba_bios.bin. This REV does NOT change
     * where the GBA consumer actually reads its BIOS; it adds the
     * shared service and reports whether a valid USB-staged BIOS is
     * reachable, so the operator can see the migration path is wired
     * end-to-end. Adapter-side wire-up (letting gpSP load from
     * /luaport_usb/bios/gba/) is a separately-authorized future step
     * since the GBA consumer is pinned (see LUAPORT_USB_STAGE2b_HANDOFF.md). */
    {
        static const luaport_firmware_spec_t gba_fw = {
            .sysname = "gba",
            .filenames = { "gba_bios.bin", "GBA_BIOS.BIN", 0 },
            .expected_size = 16384u,
            .identity_b0   = 0x18u,
            .identity_check = 1,
        };
        char fw_path[128];
        luaport_firmware_result_t fw = {0};
        int ok = luaport_firmware_find_usb(G, D, &gba_fw, fw_path, sizeof(fw_path), &fw);
        if (ok) {
            printf("FIRMWARE: [gba] USB candidate OK: %s  size=%u  b0=0x%02x  idx=%d  tried=%d\n",
                   fw_path, (unsigned)fw.size, (unsigned)fw.b0, fw.filename_idx, fw.candidates_tried);
        } else if (fw.candidates_tried > 0) {
            const char *why = fw.reject_code == 1 ? "size mismatch"
                           :  fw.reject_code == 2 ? "identity byte 0 fail"
                           :                        "open/read fail";
            printf("FIRMWARE: [gba] USB candidate REJECTED (%s) tried=%d last=%s size=%u b0=0x%02x\n",
                   why, fw.candidates_tried, fw_path, (unsigned)fw.size, (unsigned)fw.b0);
        } else {
            printf("FIRMWARE: [gba] no USB candidate reachable under %s/gba/\n",
                   LUAPORT_USB_BIOS_DIR);
        }

        /* GBA_USB_BIOS: publish the result into the launch block's universal
         * firmware record. The GBA consumer reads this through
         * luaport_fw_bridge_path() via the m3_bios_usb_source hook it
         * installs in its startup, selecting the USB BIOS as candidate 0
         * before falling through to the qualified /temp0 primary. */
        if (g_lpl) {
            g_lpl->fw_magic        = ok ? LPL_FW_MAGIC : 0;
            g_lpl->fw_flags        = ok ? LPL_FW_F_READY : (fw.candidates_tried > 0 ? LPL_FW_F_REJECTED : 0);
            g_lpl->fw_system       = LPL_SYS_GBA;
            g_lpl->fw_size         = fw.size;
            g_lpl->fw_b0           = fw.b0;
            g_lpl->fw_reject_code  = (unsigned char)fw.reject_code;
            g_lpl->fw_pad[0] = g_lpl->fw_pad[1] = 0;
            for (unsigned i = 0; i < sizeof(g_lpl->fw_path); i++) g_lpl->fw_path[i] = 0;
            if (ok) {
                unsigned i = 0;
                for (; i < sizeof(g_lpl->fw_path) - 1 && fw_path[i]; i++)
                    g_lpl->fw_path[i] = fw_path[i];
                g_lpl->fw_path[i] = 0;
            }
        }
    }

    /* ---- V2: asset pack ------------------------------------------------- */
    {
        /* USB_STAGE2a: USB-first assets pack open with /temp0 fallback.
         * Same contract as the REV3.21 artwork USB-first loop: the USB mount
         * (performed later in this init path for USB_ROM_MOUNT=1 builds)
         * exposes `/luaport_usb` through the same sceKernelOpen/Read path
         * that already carries ROMs; a successful assets_load from USB
         * swaps in the USB pack. assets_load's own LPAK-magic + header +
         * entry-table validation decides success -- an invalid USB pack
         * returns 0 and we fall through to `/temp0` cleanly. No half-loaded
         * state (load_pack zeroes the out pointers on failure).
         *
         * ORDERING: the USB mount runs BEFORE this block only when the mount
         * block has been lifted above it (same lift that USB_STAGE1 applied
         * for the art-pack-open loop). With that lift, luaport_storage_usb_root()
         * is non-NULL here on USB_ROM_MOUNT=1 builds when a drive is mounted;
         * without the lift the USB attempt is a safe no-op and /temp0 carries. */
        u64 t0 = plat_time_us();
        int ok = 0;
        const char *usb_root = luaport_storage_usb_root();
        if (usb_root) {
            char usb_path[64];
            if (luaport_assets_usb_path(usb_path, sizeof(usb_path))) {
                ok = assets_load(G, mmap, kopen, kread, kclose, usb_path);
                if (ok) printf("ASSETS: opened USB pack %s\n", usb_path);
            }
        }
        if (!ok) {
            char temp0_path[64];
            if (luaport_assets_temp0_path(temp0_path, sizeof(temp0_path))) {
                ok = assets_load(G, mmap, kopen, kread, kclose, temp0_path);
                if (ok) printf("ASSETS: opened /temp0 fallback pack %s\n", temp0_path);
            }
            if (!ok) ok = assets_load(G, mmap, kopen, kread, kclose, GUIREV2_ASSET_PATH);
        }
        printf("ASSETS: %s in %lu us\n", ok ? "ready" : "ABSENT -- drawn visuals, no audio pack", (unsigned long)(plat_time_us() - t0));
    }
    g_font[TK_TITLE] = assets_font("font_title");
    g_font[TK_TILE]  = assets_font("font_tile");
    g_font[TK_UI]    = assets_font("font_ui");
    g_font[TK_SMALL] = assets_font("font_small");
    printf("ASSETS: fonts title=%d tile=%d ui=%d small=%d\n", !!g_font[0], !!g_font[1], !!g_font[2], !!g_font[3]);
/* N64FE UI BEGIN tile art table sized for every tile */
#if GUIREV2_N64_FRONTEND
    static const asset_img_t *g_art[FE_TILE_CAP]; int art_n = 0;
    for (int i = 0; i < N_CONSUMERS && i < FE_TILE_CAP; i++) { g_art[i] = assets_img(g_consumers[i].art); art_n += !!g_art[i]; }
    const asset_img_t *backdrop = assets_img("backdrop");
    printf("ASSETS: art %d/%d backdrop=%d\n", art_n, N_CONSUMERS, !!backdrop);
#else
/* N64FE UI END */
    static const asset_img_t *g_art[7];
    for (int i = 0; i < N_CONSUMERS && i < 7; i++) g_art[i] = assets_img(g_consumers[i].art);
    const asset_img_t *backdrop = assets_img("backdrop");
    printf("ASSETS: art %d/%d backdrop=%d\n",
           (!!g_art[0]) + (!!g_art[1]) + (!!g_art[2]) + (!!g_art[3]) + (!!g_art[4]) + (!!g_art[5]) + (!!g_art[6]), N_CONSUMERS, !!backdrop);
/* N64FE UI BEGIN tile art table sized for every tile (end) */
#endif
/* N64FE UI END */

    {   /* REV3.11c: per-system art packs, streamed through a bounded cache */
        u64 t0 = plat_time_us();
        static struct artc_ctx_s { void *G, *open, *pread, *lseek, *read, *close, *usleep, *create; } ac;
        ac.G = G; ac.open = kopen; ac.read = kread; ac.lseek = klseek; ac.close = kclose;
        ac.pread  = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelPread");
        ac.usleep = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelUsleep");
        ac.create = SYM(G, D, LIBKERNEL_HANDLE, "scePthreadCreate");
        void *smem = dmem_alloc((u64)GUIREV2_ART_SLOTS * GUIREV2_ART_SLOT_BYTES);
        void *tmem = dmem_alloc(GUIREV2_ART_TABLE_BYTES);
        if (!smem || !tmem) printf("ART: no direct memory for the cache -- placeholder covers\n");
        else {
            artc_ops_t ops = { &ac, artc_ps5_open, artc_ps5_pread, artc_ps5_close, artc_ps5_sleep, artc_ps5_thread };
            artc_init(&ops, smem, GUIREV2_ART_SLOTS, GUIREV2_ART_SLOT_BYTES, tmem, GUIREV2_ART_TABLE_BYTES);
            int opened = 0, usb_opened = 0;
            for (int i = 0; i < N_CONSUMERS - 1; i++) {
                /* REV3.20 Stage 1: USB-first artwork pack open with /temp0
                 * fallback. The pack is read via the same sceKernelOpen/Pread
                 * ops already used against /luaport_usb for ROMs, so a
                 * successful USB open streams the pack directly from USB. A
                 * missing or unreadable USB pack falls through cleanly to the
                 * hardware-proven /temp0 landing surface -- zero regression
                 * vs. the pre-USB behavior when the USB artwork folder is
                 * empty or the drive is absent. */
                char lcode[16]; int cn = 0;
                for (const char *q = g_consumers[i].code; *q && cn < 15; q++)
                    lcode[cn++] = (char)((*q >= 'A' && *q <= 'Z') ? *q + 32 : *q);
                lcode[cn] = 0;

                int this_opened = 0;
                const char *usb_root = luaport_storage_usb_root();
                if (usb_root) {
                    char usb_path[96];
                    if (luaport_artwork_usb_path(lcode, usb_path, sizeof(usb_path))) {
                        if (artc_open_system(i, usb_path) > 0) {
                            printf("ART: [%s] opened USB pack %s\n", g_consumers[i].code, usb_path);
                            this_opened = 1; opened++; usb_opened++;
                        }
                    }
                }
                if (!this_opened) {
                    char path[64];
                    if (luaport_artwork_temp0_path(lcode, path, sizeof(path))) {
                        if (artc_open_system(i, path) > 0) opened++;
                    }
                }
            }
            if (usb_opened) printf("ART: USB-first open hit for %d system(s); /temp0 fallback carried the rest\n", usb_opened);
            void *hmem = dmem_alloc((u64)GUIREV2_HERO_SLOTS * GUIREV2_HERO_SLOT_BYTES);
            int hs = hmem ? artc_init_hero_pool(hmem, GUIREV2_HERO_SLOTS, GUIREV2_HERO_SLOT_BYTES) : 0;
            printf("ART: %d system pack(s) open, cache %u slots x %u KB + %d hero slots x %u KB, pread=%d, in %lu us\n", opened, GUIREV2_ART_SLOTS,
                   GUIREV2_ART_SLOT_BYTES / 1024, hs, GUIREV2_HERO_SLOT_BYTES / 1024, !!ac.pread, (unsigned long)(plat_time_us() - t0));
        }
    }

    /* ---- V2: audio ------------------------------------------------------- */
    {
        const asset_pcm_t *confirm = assets_pcm("sfx_confirm");
        g_launch_pcm = (s16 *)dmem_alloc((u64)LFX_SND_FRAMES * 4u);            /* REV3.15g3a: 115,200 bytes of the direct block */
        if (g_launch_pcm) { u64 ts = plat_time_us(); lfx_synth_launch(g_launch_pcm); printf("AUDIO: launch sound synthesised (%u frames, %lu us)\n", (unsigned)LFX_SND_FRAMES, (unsigned long)(plat_time_us() - ts)); }
        else printf("AUDIO: no room for the launch sound -- Play keeps the Confirm sound\n");
        if (confirm) g_confirm_slot = *confirm; else { g_confirm_slot.pcm = g_launch_pcm; g_confirm_slot.frames = 0; g_confirm_slot.loop = 0; }
        const asset_pcm_t *sfx[AMIX_SFX_N] = { assets_pcm("sfx_tick"), (confirm || g_launch_pcm) ? &g_confirm_slot : 0, assets_pcm("sfx_back"), assets_pcm("sfx_whoosh") };
/* FABLE V1 BEGIN F2 sounds: the four new sounds, each falling back to the sound its action had */
#if GUIREV2_FABLE_V1
        {
            static const char *const nm[4] = { "sfx_enter", "sfx_home", "sfx_toggle", "sfx_exit" };
            static const u8 was[4] = { AMIX_SFX_WHOOSH, AMIX_SFX_BACK, AMIX_SFX_CONFIRM, AMIX_SFX_CONFIRM };
            for (int k = 0; k < 4; k++) { const asset_pcm_t *p = assets_pcm(nm[k]); sfx[AMIX_SFX_ENTER + k] = p ? p : sfx[was[k]]; }
        }
#endif
/* FABLE V1 END */
        const asset_pcm_t *music = assets_pcm("music_ambient");
        int mode = (a_rc == PLAT_AUD_OK && assets_ready()) ? amix_start(G, D, music, sfx) : AMIX_OFF;
        printf("AUDIO: mixer %s (music=%d sfx=%d%d%d%d) a_rc=%d\n",
               mode == AMIX_THREADED ? "THREADED" : mode == AMIX_MAINTHREAD ? "MAIN-THREAD FALLBACK" : "OFF",
               !!music, !!sfx[0], !!sfx[1], !!sfx[2], !!sfx[3], a_rc);
    }
    artc_start();
    printf("ART: loader %s\n", artc_mode() == ARTC_THREADED ? "THREADED" : artc_mode() == ARTC_SYNC ? "SYNC FALLBACK (one load per frame)" : "OFF");

    /* REV3.20 USB Stage 1: the USB mount block previously lived here; it was
     * lifted above the art-pack-open loop so USB-first artwork lookup sees
     * the mount. The library scan below consumes the mount through
     * g_lib_meta[] roots exactly as before. */
    static library_t  g_lib = {0};
    static u8         g_dirbuf[0x2000];
    int lib_fc = 0;

    /* REV3.13u1: scan_want tracks which consumer we are waiting on (-1 = none) */
    int g_scan_want = -1;

    {   /* UI-06: one bounded index pool for every system (a byte budget, not a game count) */
        void *lp = dmem_alloc(GUIREV2_LIB_POOL_BYTES);
        library_pool_init(lp, lp ? GUIREV2_LIB_POOL_BYTES : 0);
        printf("LIB: index pool %s, %lu KB (compact sorted index: 48 B per game + its file name; no fixed game count)\n",
               lp ? "in direct memory" : "FALLBACK (static, direct memory short)", (unsigned long)(library_pool_size() / 1024));
    }
    fav_load(G, D);                                                            /* UI-08: before the scans, so items get their favorite flags */
/* N64FE BACKEND BEGIN graphics settings: load */
#if GUIREV2_N64_FRONTEND
    gfx_load(G, D);
/* FABLE V1 BEGIN A1 audio: apply the remembered volumes */
#if GUIREV2_FABLE_V1
    fv1_aud_load();
#endif
/* FABLE V1 END */
#endif
/* N64FE BACKEND END */
    if (g_lib_meta[0].roots[0]) {
        library_set_title_resolver(lib_title_resolver, (void *)0L);
        scan_timed(&g_lib, G, D, &g_lib_meta[0], g_dirbuf, sizeof(g_dirbuf));
        __builtin_memcpy(&g_lib_cache[0], &g_lib, sizeof(library_t));
        g_lib_state[0] = LIB_CACHE_READY;
        printf("LIB: startup cache stored for %s (%d games)\n", g_consumers[0].name, g_lib.n_games);
    }
    resolve_art(&g_lib, 0);
    /* REV3.19 artbot: at boot, sweep every OTHER configured system so the PC
       companion captures the full inventory in one quiet-silence slice (no
       need to navigate the picker to make each one emit). Each scan includes
       USB and /temp0 roots because g_lib_meta[] already lists both. g_lib is
       reused as a scratch buffer (no extra large stack/static) and the
       opening system is restored at the end so the dashboard behaves
       identically to before this REV. */
    for (int ci = 1; ci < N_CONSUMERS - 1 && ci < LIB_CACHE_MAX; ci++) {
        if (!g_lib_meta[ci].roots[0]) continue;
        if (g_lib_state[ci] == LIB_CACHE_READY) continue;
        __builtin_memset(&g_lib, 0, sizeof(library_t));
        library_set_title_resolver(lib_title_resolver, (void *)(long)ci);
        scan_timed(&g_lib, G, D, &g_lib_meta[ci], g_dirbuf, sizeof(g_dirbuf));
        __builtin_memcpy(&g_lib_cache[ci], &g_lib, sizeof(library_t));
        g_lib_state[ci] = LIB_CACHE_READY;
        printf("LIB: startup cache stored for %s (%d games)\n", g_consumers[ci].name, g_lib.n_games);
        resolve_art(&g_lib, ci);
    }
    if (g_lib_meta[0].roots[0] && g_lib_state[0] == LIB_CACHE_READY) {
        __builtin_memcpy(&g_lib, &g_lib_cache[0], sizeof(library_t));
        resolve_art(&g_lib, 0);
    }
    for (int ci = 0; ci < LIB_CACHE_MAX && ci < N_CONSUMERS - 1; ci++)        /* UI-08: favorite flags on every scanned library (items are shared with g_lib) */
        if (g_lib_state[ci] == LIB_CACHE_READY) lib_cache_favsync(&g_lib_cache[ci], ci);
    fav_resolve_all();
    {   /* C6: favorites whose ROM is not (or no longer) on a drive keep their cover and title; then the resident-table summary */
        u64 tr = plat_time_us();
        for (int i = 0; i < g_favs.n; i++) artc_resolve(g_favs.e[i].sys < (u8)(N_CONSUMERS - 1) ? g_favs.e[i].sys : 0, g_favs.e[i].key);
        u32 rk, rc, rb, rn; u64 rby; artc_resident_info(&rk, &rc, &rb, &rn, &rby);
        if (rc) printf("ART: resident %u/%u games, %u B; %u index reads, %lu B; favs %lu us\n",
                       (unsigned)rk, (unsigned)rc, (unsigned)rb, (unsigned)rn, (unsigned long)rby, (unsigned long)(plat_time_us() - tr));
    }
    printf("LIB: index pool used %lu of %lu KB after the boot sweep (GBA %d games / %d found, SNES %d / %d)\n",
           (unsigned long)(library_pool_used() / 1024), (unsigned long)(library_pool_size() / 1024),
           g_lib_cache[0].n_games, g_lib_cache[0].n_found, g_lib_cache[1].n_games, g_lib_cache[1].n_found);
#if GUIREV2_MOUNT_PROBE
    mount_probe(G, D, g_dirbuf, sizeof(g_dirbuf));
#else
    printf("MOUNT: probe disabled for this build (GUIREV2_MOUNT_PROBE=0)\n");
#endif

    focus_state_t fs = { REG_PICKER, 0, 0, 0, 0 };
    edge_t btn = { 0, 0, 0, 0 };
    struct plat_pad_state pad = {0};
    uint32_t frame_id = 0;
    u64 prev_present_us = 0; u32 present_stall_run = 0;   /* REV3.12r: present-stall probe */
    u64 t_start_us = plat_time_us();

    static perf_t perf;
    perf_reset_window(&perf);
    perf.session_t0_us = t_start_us; perf.session_frames = 0;

    printf("DMEM: %lu of %lu bytes used (packs + buffers); flexible mmaps this session: arena only%s\n",
           (unsigned long)dmem_used(), (unsigned long)dmem_size(), dmem_ready() ? "" : " + everything (fallback)");
    {   /* G5: everything this image set up (arena, 2 threads, video/pad/audio/USB/savedata libraries, packs) is charged by here */
        flex_init_done = lpf_avail(G, flexfn);
        printf("FLEX INIT DONE: avail %ld B (%ld B since entry; %ld B beyond the arena = threads + libraries + anything else)\n",
               (long)flex_init_done, (long)lpf_delta(flex_init_done, flex_entry), (long)lpf_delta(flex_init_done, flex_arena));
    }
    if (bgcache) {
        fb_t bgfb = { .pixels = bgcache, .w = SCR_W, .h = SCR_H, .pitch = SCR_W };
        u64 t0 = plat_time_us();
        bake_background(&bgfb, backdrop);
        printf("PERF: background baked (%s) in %lu us\n", backdrop ? "pack plate" : "procedural", (unsigned long)(plat_time_us() - t0));
    }

    int32_t  flow_off_q8 = 0, flow_cur_q8 = 0;
    uint32_t flow_t0_ms  = 0;

    /* ---- animated background + reactive floor fog -------------------- */
    int anim_tier = ANIM_TIER_FULL;
    {
        u64 t0 = plat_time_us();
        anim_init(0xA51C3u);
        printf("ANIM: init in %lu us: ribbons=%d nebulae=%d stars=%d particles=%d tier=%d est_px tier2=%lu tier1=%lu tier0=%lu budget_cpu_us=%u\n",
               (unsigned long)(plat_time_us() - t0), anim_ribbons(), anim_nebulae(), anim_stars(), anim_particles(), anim_tier,
               (unsigned long)anim_pixels_est(2), (unsigned long)anim_pixels_est(1), (unsigned long)anim_pixels_est(0), (unsigned)ANIM_CPU_BUDGET_US);
        fog_init(0xF06u);
        fog_set_scene(FLOW_FLOOR, FLOW_FLOOR - 80, FLOW_FLOOR + 176, g_consumers[0].accent & 0x00FFFFFFu, 256);
        for (int i = 0; i < N_CONSUMERS && i < 8; i++) { g_tile_dom[i] = g_art[i] ? artc_dominant_color(g_art[i]) : 0; if (!g_tile_dom[i]) g_tile_dom[i] = g_consumers[i].accent & 0x00FFFFFFu; }
        printf("NEON: console artwork dominant colours gba=%06x snes=%06x ps1=%06x ps2=%06x dc=%06x gc=%06x sys=%06x\n",
               (unsigned)g_tile_dom[0], (unsigned)g_tile_dom[1], (unsigned)g_tile_dom[2], (unsigned)g_tile_dom[3], (unsigned)g_tile_dom[4], (unsigned)g_tile_dom[5], (unsigned)g_tile_dom[6]);
        g_dash_glow = g_tile_dom[0]; g_sel_glow = g_tile_dom[0];
        flow3d_style(&g_st_gloss, 1); flow3d_style(&g_st_ph, 2);
        flow3d_style(&g_st_far, 0); g_st_far.contact = 0; g_st_far.top_edge = 0; g_st_far.refl_pct = 0; g_st_far.corner_r = 0;
        flow3d_style(&g_st_sel, 1); g_st_sel.sweep_peak = 24; g_st_sel.sweep_w_q16 = 120 << 16; g_st_sel.top_edge = 0x90;
        g_st_ph.sweep_w_q16 = 120 << 16;  /* placeholders on focus get the same broad, soft light */
        printf("FLOW: materials ready; framing shelf: centre %d deg (selected: plain blue-white reflective edge, no printed side), left up to %d deg, right up to %d deg, %d cases visible, painter order by depth; reflections %d/%d/%d/%d %%; bold additive 2x2 halo r%d (fixed cool, round corners); light sweep 11 s; media thickness gba=%d snes=%d\n", FLOW_YAW_C, FLOW_YAW_L, FLOW_YAW_R, 2 * FLOW_RINGS + 1, FLOW_REFL_SEL, FLOW_REFL_R1, FLOW_REFL_R2, FLOW_REFL_R3, FLOW_HALO_R, g_consumers[0].thick, g_consumers[1].thick);
        spine_init();
        dcov_init();
        printf("FOG: init: 64x16 cell field, est_px full=%lu half=%lu (shares the anim tier)\n",
               (unsigned long)fog_pixels_est(2), (unsigned long)fog_pixels_est(1));
    }

    /* ---- REV3.11d: baked page plate (direct memory; optional) ---------- */
    u32 *page_plate = bgcache ? (u32 *)dmem_alloc(GUIREV2_SHADOW_BYTES) : 0;
    u32 *hero_plate = page_plate ? (u32 *)dmem_alloc(HERO_PLATE_BYTES) : 0;       /* REV3.12r2: 760 rows (5.8 MB), not a full plate */
    int  plate_ci = -1, bake_posted = 0; u64 bake_t0 = 0;
    u64  hero_cur = 0, hero_tgt = 0;           /* keys: baked into hero_plate / wanted */
    uint32_t hero_t0 = 0; int hero_fading = 0, hero_suspend_req = 0;   /* REV3.12o: a press during a crossfade asks for suspension */
    int hero_stale = 0; uint32_t hero_stale_t0 = 0, hero_stale_frames = 0;   /* REV3.12p: latest hero shown store-only until the plate is finished on a settled frame */
    u32 *hero_sc[2] = { hero_plate ? (u32 *)dmem_alloc(HERO_PLATE_BYTES) : 0, hero_plate ? (u32 *)dmem_alloc(HERO_PLATE_BYTES) : 0 };   /* REV3.12r: two scratch plates for the loader-thread pipeline */
    int  hero_pipe = (hero_sc[0] && hero_sc[1] && artc_mode() == ARTC_THREADED);
    u32 *hero_show = 0;                        /* scratch plate shown during a fade (0: hero plate / page plate) */
    int  hero_jb = -1, hero_job_final = 0;     /* scratch index the loader thread is writing (-1: none); whether that step is the final plate */
    u32  hero_gen = 0, hero_job_gen = 0;       /* a cancelled fade bumps the generation: a late result is dropped */
    printf("PERF: page plate %s, hero plate %s\n", page_plate ? "allocated (baked per consumer on page entry)" : "unavailable -- dynamic page bodies",
           hero_plate ? "allocated (crossfade per selected game)" : "unavailable");
    printf("PERF: hero pipeline %s (2 scratch plates x %lu KB direct memory)\n", hero_pipe ? "ON: crossfade steps and final plates composed on the loader thread, render thread copies only" : "OFF (buffers or loader thread unavailable): REV3.12q render-thread compose", (unsigned long)(HERO_PLATE_BYTES / 1024));

    /* ---- REV3.11 screens ---------------------------------------------- */
    screen_t     screen = SCR_DASH;
    page_state_t ps = { PG_FLOW, 0, 0, 0 };
    int          page_ci = 0;
    static int   lib_fc_by[8];                 /* remembered focus per consumer */
    int          trans = TR_NONE; uint32_t trans_t0 = 0;
    uint32_t     last_nav_ms = 0;
    int          dash_scroll = 0;              /* UI-08: dashboard vertical scroll (px, eased) */
    const int    TW = 250, TH = 330, GAP = 16;
    const int    row_w = N_CONSUMERS * TW + (N_CONSUMERS - 1) * GAP;
    const int    row_x = (SCR_W - row_w) / 2, row_y = 232;
/* N64FE UI BEGIN picker scroll: the window */
#if GUIREV2_N64_FRONTEND
    fe_pick_init(&g_pick, N_CONSUMERS, SCR_W, TW, GAP); (void)row_x;
    printf("UI: consumer picker: %d tiles, %d fit side by side, window at x %d%s\n", g_pick.n, g_pick.vis, g_pick.x0, g_pick.vis < g_pick.n ? " (scrolls)" : "");
#endif
/* N64FE UI END */
    printf("UI: REV3.11 pages ready (consumers=%d, menu rows=%d, actions=%d)\n", N_CONSUMERS, N_PAGE_MENU, N_ACTIONS);
    tile_plates_init(TW, TH, g_art, N_CONSUMERS);                         /* REV3.12j: after fonts + art, before the first frame */
    printf("DMEM: FINAL %lu of %lu bytes used after ALL buffers incl. tile faces/plates (%lu KB free); no allocation happens after this line\n",
           (unsigned long)dmem_used(), (unsigned long)dmem_size(), (unsigned long)((dmem_size() - dmem_used()) / 1024));   /* REV3.12r3: the frame loop never allocates direct memory */

    /* ---- REV3.14g1: Play / launch / return state ------------------------- */
    int      launch_req = 0, do_launch = 0; uint32_t launch_t0 = 0;
    int      resume_page = -1;                 /* consumer page to reopen on the first frame after a game (-1: none) */
    int      input_armed = 1;                  /* 0 after a game until the whole pad has been released once */
    int      launch_phase = 0;                 /* REV3.15g3a: 0 browsing, 1 arm (cover readiness), 2 pop, 3 fade, 4 splash hold */
    uint32_t pop_t0 = 0, fade_t0 = 0;
    int      splash_posted = 0, astop_posted = 0, splash_fbs = 0;   /* splash_fbs: framebuffers that hold the finished splash */
    u32      fx_frames = 0; u64 fx_max_us = 0;
    static char play_msg[48];                  /* why the last launch did not play; shown as the Play row's subtext for that game */
    int      play_msg_fc = -1;
    play_msg[0] = 0;
    /* ---- G5 AUTO-CYCLE harness: a scripted operator on this frontend's OWN input path ----
       Off unless the shell wrote a valid record (product behaviour unchanged). While on, an
       idle real pad is replaced by one scripted press every AUTO_COOL_FRAMES frames, after
       auto_dwell_ms of normal browsing per entry: dashboard -> GBA page -> game
       (auto_done % games) -> Play (the real G3a launch path, sound/pop/fade/splash included);
       after auto_cycles launches it presses the exit chord (the real operator-exit path, so
       the close probe runs). ANY real pad input cancels it for good. */
#define AUTO_COOL_FRAMES 12u
    int      auto_on   = g_lpl && lpl_auto_on(g_lpl);
    int      auto_halt = 0;                    /* 1: a fail-safe fired -- no more launches, press the exit chord after the dwell */
    u32      auto_next = 0, auto_cool = 0;
    if (g_lpl && g_lpl->auto_magic == LPL_AUTO_MAGIC)
        printf("AUTO: harness %s -- launches requested %u, done %u, dwell %u ms, play %u frames, flags 0x%x; any real pad input cancels it\n",
               auto_on ? "ON" : "present but not driving", (unsigned)g_lpl->auto_cycles, (unsigned)g_lpl->auto_done,
               (unsigned)g_lpl->auto_dwell_ms, (unsigned)g_lpl->auto_play_frames, (unsigned)g_lpl->auto_flags);
    if (auto_on) {
        /* FAIL-SAFES, evaluated once per frontend entry with this entry's INIT DONE reading
           (everything this image needs is already charged, so it is the honest "what is left"):
           1. LIFECYCLE: the previous launch did not end cleanly, ran silent, or the shell BLOCKED launches.
           2. LOW MEMORY: less than LPL_AUTO_FLEX_FLOOR left -- a hand-off needs ~7.5 MiB, the floor is 16 MiB.
           3. DEGRADING: this entry has more than LPL_AUTO_FLEX_STEP_MAX less than the previous one (a G4-style cycle).
           Any of them ends the harness: no more Play presses, the exit chord after the dwell, reason in the record. */
        int rcode = (g_lpl->shell_flags & LPL_SF_RETURNED) ? (g_lpl->res_ext_status ? g_lpl->res_ext_status : ((g_lpl->res_flags & LPL_RF_WROTE) ? g_lpl->res_session : 0)) : 0;
        s64 now = flex_init_done, prev = (s64)g_lpl->auto_mem_prev;
        if ((g_lpl->shell_flags & LPL_SF_BLOCKED) || rcode != 0 || ((g_lpl->shell_flags & LPL_SF_RETURNED) && (g_lpl->res_flags & LPL_RF_SILENT))) {
            auto_halt = 1; g_lpl->auto_flags |= LPL_AUTO_F_LIFECYCLE;
            printf("AUTO: STOP (lifecycle) after %u launches -- previous result %d, res_flags 0x%x, shell flags 0x%x; no further launches, exit chord follows\n",
                   (unsigned)g_lpl->auto_done, rcode, (unsigned)g_lpl->res_flags, (unsigned)g_lpl->shell_flags);
        } else if (now >= 0 && now < (s64)LPL_AUTO_FLEX_FLOOR) {
            auto_halt = 1; g_lpl->auto_flags |= LPL_AUTO_F_LOW_MEMORY; g_lpl->auto_mem_stop = (unsigned)now;
            printf("AUTO: STOP (low memory) after %u launches -- %ld B of flexible memory left, floor %u B; no further launches, exit chord follows\n",
                   (unsigned)g_lpl->auto_done, (long)now, (unsigned)LPL_AUTO_FLEX_FLOOR);
        } else if (now >= 0 && prev > 0 && prev - now > (s64)LPL_AUTO_FLEX_STEP_MAX) {
            auto_halt = 1; g_lpl->auto_flags |= LPL_AUTO_F_DEGRADING; g_lpl->auto_mem_stop = (unsigned)now;
            printf("AUTO: STOP (degrading) after %u launches -- this entry has %ld B, the previous had %ld B (%ld B lost in one cycle, limit %u B); no further launches, exit chord follows\n",
                   (unsigned)g_lpl->auto_done, (long)now, (long)prev, (long)(prev - now), (unsigned)LPL_AUTO_FLEX_STEP_MAX);
        } else {
            printf("AUTO: fail-safes clear at entry -- %ld B available (floor %u B), previous entry %ld B, last result %d\n",
                   (long)now, (unsigned)LPL_AUTO_FLEX_FLOOR, (long)prev, rcode);
        }
        if (now >= 0) g_lpl->auto_mem_prev = (unsigned)now;
    }
    if (g_lpl && (g_lpl->shell_flags & LPL_SF_RETURNED)) {
        int code = g_lpl->res_ext_status ? g_lpl->res_ext_status : ((g_lpl->res_flags & LPL_RF_WROTE) ? g_lpl->res_session : 0);
        input_armed = 0;                       /* the game's exit chord is also this frontend's exit chord */
/* UX1 RESUME BEGIN */
#if GUIREV2_RESUME_ANY
        {   /* UX1: reopen the library page of WHICHEVER system launched the game, on the game that was played -- the
               pre-UX1 block below did this for GBA only, so every other system came back to the dashboard. The launch
               context (ctx[0] system, ctx[1] sorted index, ctx[2] valid) is recorded at Play for every system, and
               every system's library was scanned and cached during start-up above (g_lib holds system 0's here). The
               index is a hint: the game is confirmed -- or found again -- by the launched file's name, so a library
               that changed while the game ran still lands on the right cover. No usable library = the dashboard, as
               before. Nothing here names a system: a new adapter resumes the same way without touching this block. */
            const int nsys = N_CONSUMERS - 1 < LIB_CACHE_MAX ? N_CONSUMERS - 1 : LIB_CACHE_MAX;
            const int rs = ui_resume_system(g_lpl->ctx[2] == 1u, g_lpl->ctx[0], nsys);
            const char *where = "the dashboard", *why = "no valid launch context";
            int fc = -1;
            if (rs >= 0) {
                why = "library empty or not ready";
                if (g_lib_meta[rs].roots[0] && g_lib_state[rs] == LIB_CACHE_READY && g_lib_cache[rs].n_games > 0) {
                    int how;
                    if (rs != 0) { __builtin_memcpy(&g_lib, &g_lib_cache[rs], sizeof(library_t)); resolve_art(&g_lib, rs); }   /* as the picker does on a cache hit */
                    fc = ui_resume_index(g_lpl->path, (int)sizeof(g_lpl->path), g_lpl->ctx[1], g_lib.n_games, resume_name_cb, &g_lib, &how);
                    resume_page = rs; lib_fc_by[rs] = fc; play_msg_fc = fc; where = g_consumers[rs].name;
                    why = how == UIR_HINT ? "index confirmed by file name" : how == UIR_NAME ? "found again by file name" : "index kept, file name not found";
                }
            }
            printf("PLAY: resume target: %s, game %d (%s)\n", where, fc, why);
        }
#else
/* UX1 RESUME END */
        if (g_lpl->ctx[2] == 1u && g_lpl->ctx[0] == LPL_SYS_GBA && g_lib.n_games > 0) {
            resume_page = (int)LPL_SYS_GBA;
            lib_fc_by[resume_page] = (int)g_lpl->ctx[1] < g_lib.n_games ? (int)g_lpl->ctx[1] : 0;
            play_msg_fc = lib_fc_by[resume_page];
        }
/* UX1 RESUME BEGIN */
#endif
/* UX1 RESUME END */
        if (code != 0) snprintf(play_msg, sizeof play_msg, (g_lpl->res_flags & LPL_RF_PLAYED) ? "stopped early (code %d)" : "could not start (code %d)", code);
        else if (g_lpl->res_flags & LPL_RF_SILENT) snprintf(play_msg, sizeof play_msg, "played WITHOUT SOUND: no audio port (see log)");   /* G4: contained, reported, never hidden */
        printf("PLAY: back from a game: result %d (%s), reopening %s at game %d\n", code, (code || (g_lpl->res_flags & LPL_RF_SILENT)) ? play_msg : "played and ended cleanly",
               resume_page >= 0 ? g_consumers[resume_page].name : "the dashboard", resume_page >= 0 ? lib_fc_by[resume_page] : -1);
/* USB1 MIRROR_PS1 BEGIN */
#if GUIREV2_MIRROR_PS1
        /* USB1: PS1 adapter of the universal save service. After a CLEAN PS1 return (the clean-return test of the
         * GBA and SNES blocks) and only when the operator policy enables system 2, the two /savedata0/psx master
         * cards of the game just played (save id handed over by the PS1 consumer in reserved0[2..11]) are checked
         * and handed to the SAME two-slot core (saves/psx/<uid>, saves/psx2/<uid>, member card.mcd); a card equal to
         * the newest USB generation is skipped, a blank or malformed one refused. /temp0 is never read and nothing
         * is retried. Off (no USB access at all) without that policy. */
        if (g_lpl->ctx[2] == 1u && g_lpl->ctx[0] == LPPXA_SYSTEM_ID) {
            lppxa_report_t p_rep;
            int p_clean = ((g_lpl->shell_flags & LPL_SF_RETURNED) && !(g_lpl->shell_flags & LPL_SF_BLOCKED) &&
                           !(g_lpl->res_flags & LPL_RF_SILENT) && (g_lpl->res_ext_status == 0) &&
                           (((g_lpl->res_flags & LPL_RF_WROTE) ? g_lpl->res_session : 0) == 0)) ? 1 : 0;
            luaport_psx_mirror_run(G, D, p_clean, g_lpl->reserved0 + 2, &g_mirror_policy, (u64)plat_time_us(),
                                   g_mirror_src_sav, sizeof(g_mirror_src_sav), g_mirror_scratch,
                                   sizeof(g_mirror_scratch), &g_mirror_res, &p_rep);
        }
#endif
/* USB1 MIRROR_PS1 END */
/* N64FE BACKEND BEGIN N64 USB save backup */
#if GUIREV2_N64_FRONTEND && GUIREV2_MIRROR_N64
        /* N64 adapter of the universal save service (n64_save_mirror_adapter.c): after a CLEAN N64 return and only when
         * the operator policy enables system 3, the save of the game just played (/savedata0/n64/<id>.srm, id handed
         * over by the N64 consumer at launch-block offset 0x340) is checked and handed to the SAME two-slot core as GBA,
         * SNES and PS1 (saves/n64/<uid>, saves/n642/<uid>, member save.srm). Blank or truncated saves are refused, a save
         * equal to the newest USB generation is skipped. Off (no USB access at all) without that policy. */
        if (g_lpl->ctx[2] == 1u && g_lpl->ctx[0] == LPN6A_SYSTEM_ID) {
            lpn6a_report_t n_rep;
            int n_clean = ((g_lpl->shell_flags & LPL_SF_RETURNED) && !(g_lpl->shell_flags & LPL_SF_BLOCKED) &&
                           !(g_lpl->res_flags & LPL_RF_SILENT) && (g_lpl->res_ext_status == 0) &&
                           (((g_lpl->res_flags & LPL_RF_WROTE) ? g_lpl->res_session : 0) == 0)) ? 1 : 0;
            luaport_n64_mirror_run(G, D, n_clean, (const unsigned char *)g_lpl + LPL_OFF_CONS_SAVE_ID, &g_mirror_policy,
                                   (u64)plat_time_us(), g_n64_save_buf, sizeof(g_n64_save_buf), g_mirror_scratch,
                                   sizeof(g_mirror_scratch), &g_mirror_res, &n_rep);
        }
#endif
/* N64FE BACKEND END */
#if GUIREV2_GBA_SAVE_SESSION_LIVE
        /* PHASE 3B0 live observe: compare this boot's Phase-1 inventory
         * digest against the before-digest the previous image stashed in
         * ctx[3], read res_flags verbatim, and derive a conservative,
         * fail-closed verdict. Purely a diagnostic banner -- no real
         * saves are read or written at this site. */
        {
            luaport_gba_save_session_live_t live = {0};
            int ls = luaport_gba_save_session_live_observe(
                        g_lpl,
                        g_live_inv_valid ? &g_live_inv
                                         : (const luaport_gba_save_inventory_t *)0,
                        &live);
            const char *vt =
                live.verdict == LPGSL_V_OBSERVED_UNCHANGED        ? "observed_unchanged"       :
                live.verdict == LPGSL_V_OBSERVED_CHANGED          ? "observed_changed"         :
                live.verdict == LPGSL_V_OBSERVED_CHANGED_NO_WROTE ? "observed_changed_no_wrote":
                live.verdict == LPGSL_V_NOT_ARMED                 ? "not_armed"                :
                live.verdict == LPGSL_V_INCONCLUSIVE              ? "inconclusive"             :
                live.verdict == LPGSL_V_UNAVAILABLE               ? "unavailable"              :
                                                                    "unknown";
            const char *tag =
                ls == LPGSL_STATUS_OBSERVED     ? "OBSERVED"      :
                ls == LPGSL_STATUS_NOT_ARMED    ? "NOT_ARMED"     :
                ls == LPGSL_STATUS_INCONCLUSIVE ? "INCONCLUSIVE"  :
                                                  "UNAVAILABLE";
            printf("GBA SAVE SESSION LIVE: %s verdict=%s"
                   " launched=(sys=%u title='%.64s' path='%.160s')"
                   " returned=(flags=0x%x session=%d frames=%u wrote=%d played=%d silent=%d)"
                   " inventory=(before_digest=0x%08x after_count=%u after_digest=0x%08x changed=%d after_valid=%d)"
                   " classifier_passthrough=(rows=%u new=%u unchanged=%u committed=%u partial_sav=%u partial_hdr=%u removed=%u crashed=%u)"
                   " observation_complete=%d\n",
                   tag, vt,
                   live.system, g_lpl->title, g_lpl->path,
                   live.res_flags, live.res_session, live.res_frames,
                   live.wrote_set, live.played_set, live.silent_set,
                   live.before_digest, live.after_count, live.after_digest,
                   live.digest_changed, g_live_inv_valid,
                   live.delta_passthrough.row_count,
                   live.delta_passthrough.new_rows,
                   live.delta_passthrough.unchanged,
                   live.delta_passthrough.committed,
                   live.delta_passthrough.partial_sav,
                   live.delta_passthrough.partial_hdr,
                   live.delta_passthrough.removed,
                   live.delta_passthrough.crashed,
                   live.observation_complete);
#if GUIREV2_GBA_SAVE_SESSION_PERSIST
            /* PHASE 3B1 per-game observation: read the side-file written at
             * arm time, verify magic/version/FNV/sentinel, cross-check the
             * recorded before_digest31 against this cycle's ctx[3] payload,
             * and classify BEFORE vs AFTER rows by stable universal_id.
             * Fail-closed: any corruption / staleness / absence routes to
             * UNAVAILABLE or PERSIST_INVALID and the caller still has the
             * Phase 3B0 verdict above. */
            {
                luaport_save_session_persist_observe_t po = {0};
                int por = luaport_gba_save_session_persist_observe(
                    G, D,
                    live.before_digest,
                    g_live_inv_valid ? &g_live_inv : (const luaport_gba_save_inventory_t *)0,
                    g_sessobs_scratch, sizeof(g_sessobs_scratch),
                    &po);
                const char *pv =
                    po.verdict == LPSSP_V_OBSERVED_UNCHANGED   ? "observed_unchanged"   :
                    po.verdict == LPSSP_V_OBSERVED_IDENTIFIED  ? "observed_identified"  :
                    po.verdict == LPSSP_V_OBSERVED_INCONCLUSIVE? "observed_inconclusive":
                    po.verdict == LPSSP_V_PERSIST_STALE        ? "persist_stale"        :
                    po.verdict == LPSSP_V_PERSIST_INVALID      ? "persist_invalid"      :
                    po.verdict == LPSSP_V_UNAVAILABLE          ? "persist_unavailable"  :
                                                                 "unknown";
                /* FIX1: operator-mandated banner name + field layout. The
                 * banner stands on its own as "the per-game result": it
                 * carries status, read_status, snapshot_valid, delta
                 * counts, session_match, ambiguous, AND the identified
                 * cartridge (when verdict permits). No cross-reference
                 * to the ARM banner is required to parse this row. */
                const char *pt =
                    por == LPSSP_OBS_OK              ? "OK"              :
                    por == LPSSP_OBS_UNAVAILABLE     ? "UNAVAILABLE"     :
                    por == LPSSP_OBS_NOT_FOUND       ? "NOT_FOUND"       :
                    por == LPSSP_OBS_FORMAT_INVALID  ? "FORMAT_INVALID"  :
                    por == LPSSP_OBS_HEADER_CORRUPT  ? "HEADER_CORRUPT"  :
                    por == LPSSP_OBS_BODY_CORRUPT    ? "BODY_CORRUPT"    :
                    por == LPSSP_OBS_STALE           ? "STALE"           :
                                                       "INPUT";
                const char *pr =
                    po.read_status == 0                 ? "LPS_OK"            :
                    po.read_status == -1                ? "LPS_ERR_INPUT"     :
                    po.read_status == -2                ? "LPS_ERR_MOUNT"     :
                    po.read_status == -3                ? "LPS_ERR_SYSCALL"   :
                    po.read_status == -19               ? "LPS_ERR_OVERFLOW"  :
                    po.read_status == -20               ? "LPS_ERR_NOT_FOUND" :
                    po.read_status == -21               ? "LPS_ERR_READ_SHORT":
                                                          "LPS_ERR_OTHER";
                /* Identified cartridge is named only when verdict ==
                 * OBSERVED_IDENTIFIED; otherwise the ident fields are
                 * empty, per directive ("Reports unknown or ambiguous
                 * identity as INCONCLUSIVE"). */
                char uid[17]; char nat[17];
                for (unsigned i = 0; i < LPSSP_UNIVERSAL_ID_LEN; i++) uid[i] = po.identified_universal_id[i] ? po.identified_universal_id[i] : '0';
                uid[LPSSP_UNIVERSAL_ID_LEN] = 0;
                for (unsigned i = 0; i < LPSSP_NATIVE_ID_LEN; i++) nat[i] = po.identified_native_id[i];
                nat[LPSSP_NATIVE_ID_LEN] = 0;
                const int identified = (po.verdict == LPSSP_V_OBSERVED_IDENTIFIED);
                const char *icls =
                    po.identified_classification == LPSSP_C_CHANGED_SAV_ONLY ? "changed_sav_only" :
                    po.identified_classification == LPSSP_C_CHANGED_HDR_ONLY ? "changed_hdr_only" :
                    po.identified_classification == LPSSP_C_CHANGED_BOTH     ? "changed_both"     :
                    po.identified_classification == LPSSP_C_NEW              ? "new"              :
                    po.identified_classification == LPSSP_C_REMOVED          ? "removed"          :
                                                                               "unknown";
                printf("GBA SAVE SESSION PERSIST OBSERVE: status=%s verdict=%s read_status=%s"
                       " snapshot_valid=%d session_match=%d"
                       " system=%u before_digest=0x%08x armed_nonce_lo=0x%08x"
                       " before_count=%u after_count=%u"
                       " unchanged=%u changed=%u new=%u removed=%u ambiguous=%u"
                       " reported_rows=%u others_changed=%u"
                       " identified=(enabled=%d universal_id='%s' native_id='%s' class=%s)\n",
                       pt, pv, pr,
                       po.snapshot_valid, po.session_match,
                       po.system_id, po.before_digest31, po.armed_nonce_lo,
                       po.before_count, po.after_count,
                       po.unchanged_count, po.changed_count,
                       po.new_count, po.removed_count, po.ambiguous_count,
                       po.reported_rows, po.others_changed,
                       identified, identified ? uid : "", identified ? nat : "",
                       identified ? icls : "n/a");
                for (unsigned int k = 0; k < po.reported_rows; k++) {
                    const luaport_save_session_persist_row_t *r = &po.rows[k];
                    char ruid[17]; char rnat[17];
                    for (unsigned i = 0; i < LPSSP_UNIVERSAL_ID_LEN; i++) ruid[i] = r->universal_id[i] ? r->universal_id[i] : '0';
                    ruid[LPSSP_UNIVERSAL_ID_LEN] = 0;
                    for (unsigned i = 0; i < LPSSP_NATIVE_ID_LEN; i++) rnat[i] = r->native_id[i];
                    rnat[LPSSP_NATIVE_ID_LEN] = 0;
                    const char *rcls =
                        r->classification == LPSSP_C_CHANGED_SAV_ONLY ? "changed_sav_only" :
                        r->classification == LPSSP_C_CHANGED_HDR_ONLY ? "changed_hdr_only" :
                        r->classification == LPSSP_C_CHANGED_BOTH     ? "changed_both"     :
                        r->classification == LPSSP_C_NEW              ? "new"              :
                        r->classification == LPSSP_C_REMOVED          ? "removed"          :
                                                                        "unchanged";
                    printf("GBA SAVE SESSION PERSIST OBSERVE ROW[%u]: universal_id=%s native_id='%s' class=%s"
                           " before=(sv0=%u/0x%08x hdr=%u/0x%08x) after=(sv0=%u/0x%08x hdr=%u/0x%08x)\n",
                           k, ruid, rnat, rcls,
                           r->before_sv0_bytes, r->before_sv0_fnv32,
                           r->before_sv0_hdr_present, r->before_sv0_hdr_fnv32,
                           r->after_sv0_bytes, r->after_sv0_fnv32,
                           r->after_sv0_hdr_present, r->after_sv0_hdr_fnv32);
                }
#if GUIREV2_GBA_SAVE_MIRROR_ELIGIBILITY
            /* PHASE 3C0 universal read-only mirror eligibility gate:
             * build the universal input from LIVE + PERSIST + Phase-1,
             * revalidate the identified row (second Phase-1 run), probe
             * the USB mirror path RO, call the universal evaluator, and
             * emit the SAVE MIRROR ELIGIBILITY banner. The gate NEVER
             * authorizes a write (mirror_write_enabled stays 0). */
            {
                luaport_gba_save_mirror_eligibility_t me = {0};
                /* Phase 3C0: use the observer-identified row's identity as
                 * the launched identity. Consumer behavior invariance (only
                 * the launched cartridge's save can be written during its
                 * session) makes this a safe stand-in; a future phase will
                 * add independent frontend-side ROM-FNV derivation. */
                char xnat[16], xuid[16];
                for (unsigned i = 0; i < 16; i++) xnat[i] = po.identified_native_id[i];
                for (unsigned i = 0; i < 16; i++) xuid[i] = po.identified_universal_id[i];
                (void)luaport_gba_save_mirror_eligibility_run(
                    G, D, xnat, xuid,
                    &live, &po,
                    g_live_inv_valid ? &g_live_inv : (const luaport_gba_save_inventory_t *)0,
                    g_mirror_elig_scratch, sizeof(g_mirror_elig_scratch),
                    &me);
                const luaport_save_mirror_eligibility_t *er = &me.eligibility;
                const char *mv =
                    er->verdict == LPSME_V_ELIGIBLE    ? "ELIGIBLE"    :
                    er->verdict == LPSME_V_REFUSED     ? "REFUSED"     :
                    er->verdict == LPSME_V_UNAVAILABLE ? "UNAVAILABLE" :
                                                         "UNKNOWN";
                const char *ms =
                    er->status  == LPSME_S_OK          ? "OK"          :
                    er->status  == LPSME_S_INPUT       ? "INPUT"       :
                    er->status  == LPSME_S_UNAVAILABLE ? "UNAVAILABLE" :
                                                         "UNKNOWN";
                const char *mr;
                switch (er->reason) {
                case LPSME_R_NONE:                   mr = "none"; break;
                case LPSME_R_INPUT:                  mr = "input"; break;
                case LPSME_R_PERSIST_UNAVAILABLE:    mr = "persist_unavailable"; break;
                case LPSME_R_PERSIST_INVALID:        mr = "persist_invalid"; break;
                case LPSME_R_PERSIST_STALE:          mr = "persist_stale"; break;
                case LPSME_R_SESSION_MISMATCH:       mr = "session_mismatch"; break;
                case LPSME_R_SNAPSHOT_INVALID:       mr = "snapshot_invalid"; break;
                case LPSME_R_LIVE_INCOMPLETE:        mr = "live_incomplete"; break;
                case LPSME_R_LIVE_UNCHANGED:         mr = "live_unchanged"; break;
                case LPSME_R_SILENT_RETURN:          mr = "silent_return"; break;
                case LPSME_R_NOT_PLAYED:             mr = "not_played"; break;
                case LPSME_R_NOT_IDENTIFIED:         mr = "not_identified"; break;
                case LPSME_R_MULTI_CHANGE:           mr = "multi_change"; break;
                case LPSME_R_AMBIGUOUS:              mr = "ambiguous"; break;
                case LPSME_R_CLASS_UNCHANGED:        mr = "class_unchanged"; break;
                case LPSME_R_CLASS_SAV_ONLY:         mr = "class_sav_only"; break;
                case LPSME_R_CLASS_HDR_ONLY:         mr = "class_hdr_only"; break;
                case LPSME_R_CLASS_NEW:              mr = "class_new"; break;
                case LPSME_R_CLASS_REMOVED:          mr = "class_removed"; break;
                case LPSME_R_CLASS_UNKNOWN:          mr = "class_unknown"; break;
                case LPSME_R_IDENTITY_MISMATCH:      mr = "identity_mismatch"; break;
                case LPSME_R_PAIR_INCOMPLETE:        mr = "pair_incomplete"; break;
                case LPSME_R_ZERO_FNV:               mr = "zero_fnv"; break;
                case LPSME_R_INVENTORY_UNAVAILABLE:  mr = "inventory_unavailable"; break;
                case LPSME_R_INVENTORY_TRUNCATED:    mr = "inventory_truncated"; break;
                case LPSME_R_INVENTORY_READ_FAIL:    mr = "inventory_read_fail"; break;
                case LPSME_R_REVALIDATE_READ_FAIL:   mr = "revalidate_read_fail"; break;
                case LPSME_R_SOURCE_UNSTABLE:        mr = "source_unstable"; break;
                case LPSME_R_USB_MIRROR_PROBE_FAIL:  mr = "usb_mirror_probe_fail"; break;
                case LPSME_R_USB_MIRROR_CONFLICT:    mr = "usb_mirror_conflict"; break;
                case LPSME_R_HDR_UNPARSED:           mr = "hdr_unparsed"; break;
                case LPSME_R_WRITE_DISABLED:         mr = "write_disabled"; break;
                case LPSME_R_HDR_DEEP_UNAVAILABLE:   mr = "hdr_deep_unavailable"; break;
                case LPSME_R_HDR_PARSE_INVALID:      mr = "hdr_parse_invalid"; break;
                case LPSME_R_HDR_LENGTH_MISMATCH:    mr = "hdr_length_mismatch"; break;
                case LPSME_R_HDR_PAYLOAD_MISMATCH:   mr = "hdr_payload_mismatch"; break;
                case LPSME_R_ROM_IDENTITY_UNAVAILABLE: mr = "rom_identity_unavailable"; break;
                case LPSME_R_ROM_IDENTITY_MISMATCH:  mr = "rom_identity_mismatch"; break;
                default:                             mr = "unknown"; break;
                }
                char suid[17]; char snat[17];
                for (unsigned i = 0; i < LPSME_UNIVERSAL_ID_LEN; i++) suid[i] = er->selected_universal_id[i] ? er->selected_universal_id[i] : '0';
                suid[LPSME_UNIVERSAL_ID_LEN] = 0;
                for (unsigned i = 0; i < LPSME_NATIVE_ID_LEN; i++) snat[i] = er->selected_native_id[i];
                snat[LPSME_NATIVE_ID_LEN] = 0;
                /* Phase 3C1: three short, self-contained UDP records.
                 * Each line fits well under any reasonable UDP MTU and
                 * can be grepped independently. The ELIGIBILITY line is
                 * the decisive verdict; DETAIL carries the identifiers +
                 * measured FNVs; SAFETY carries every fail-closed flag
                 * including mirror_write_enabled=0 printed TWICE (once
                 * in ELIGIBILITY and again in SAFETY) so even a dropped
                 * DETAIL line never hides the disabled-write boundary.
                 * A hosted formatting test asserts each line stays
                 * under 480 bytes on worst-case ELIGIBLE input. */
                int mirror_conflict_flag = (er->mirror_sav_exists || er->mirror_hdr_exists) ? 1 : 0;
                printf("SAVE MIRROR ELIGIBILITY: status=%s verdict=%s reason=%s"
                       " mirror_write_enabled=%d\n",
                       ms, mv, mr, er->mirror_write_enabled);
                printf("SAVE MIRROR ELIGIBILITY DETAIL:"
                       " system=%u changed_rows=%u ambiguous=%u"
                       " selected_native_id='%s' selected_universal_id='%s'"
                       " sav_bytes=%u sav_fnv=0x%08x hdr_bytes=%u hdr_fnv=0x%08x"
                       " hdr_class=%u hdr_region=%u"
                       " hdr_measured_sav_fnv=0x%08x hdr_embedded_pay_fnv=0x%08x"
                       " expected_rom_fnv=0x%08x observed_rom_fnv=0x%08x\n",
                       er->system_id, er->changed_rows, er->ambiguous_rows,
                       snat, suid,
                       er->sav_bytes, er->sav_fnv32, er->hdr_bytes, er->hdr_fnv32,
                       er->hdr_class, er->hdr_embedded_region,
                       er->hdr_measured_sav_fnv32, er->hdr_embedded_pay_fnv32,
                       er->expected_rom_fnv32, er->observed_rom_fnv32);
                printf("SAVE MIRROR ELIGIBILITY SAFETY:"
                       " session_match=%d snapshot_valid=%d rom_identity_match=%d"
                       " header_parse_valid=%d payload_length_match=%d payload_checksum_match=%d"
                       " source_pair_valid=%d"
                       " revalidate_ok=(sav=%d hdr=%d) mirror_exists=(sav=%d hdr=%d)"
                       " mirror_conflict=%d mirror_write_enabled=%d\n",
                       er->session_match, er->snapshot_valid, er->rom_identity_match,
                       er->header_parse_valid, er->payload_length_match, er->payload_checksum_match,
                       er->source_pair_valid,
                       er->revalidate_ok_primary, er->revalidate_ok_companion,
                       er->mirror_sav_exists, er->mirror_hdr_exists,
                       mirror_conflict_flag, er->mirror_write_enabled);
#if GUIREV2_GBA_SAVE_MIRROR_ROM_FNV_PROBE
                /* Phase 3D0.5 FIX1 return: (1) read the reserved-label side-file
                 * written at arm time, (2) validate magic/version/FNV + bind
                 * digest31 against ctx[3], (3) restore the launch-time probe
                 * result into the in-memory latch, (4) run the three-way
                 * comparator.
                 *
                 * Status outcomes (FIX1: 10 distinct, replacing the 7 of the
                 * initial Phase 3D0.5 where UNAVAILABLE_PROBE collapsed too
                 * many distinct conditions):
                 *   PASS                               — all three match
                 *   REFUSED_PROBE                      — probe ran but returned non-OK
                 *   UNAVAILABLE_PROBE_SIDEFILE_MISSING — side-file absent at return
                 *                                        (never armed this boot)
                 *   UNAVAILABLE_PROBE_STALE            — bind_digest31 mismatch
                 *                                        (previous arm's side-file)
                 *   UNAVAILABLE_PROBE_CORRUPT          — magic/version/FNV mismatch
                 *   UNAVAILABLE_PROBE_READ_FAILED      — save_read_reserved refused
                 *                                        (USB down, etc.)
                 *   UNAVAILABLE_PATH                   — path drift between arm and return
                 *   UNAVAILABLE_HDR                    — header_parse_valid=0
                 *   UNAVAILABLE_NATIVE_ID              — GBA-ID suffix unresolved
                 *   INCONCLUSIVE                       — probe + hdr + native all
                 *                                        present but ≥1 mismatch */
                {
                    const char *status;
                    const char *probe_source;
                    u32 frontend_fnv;
                    u32 native_id_fnv;
                    u32 header_fnv;
                    int path_match;
                    int three_way_match = 0;
                    int fe_eq_nat;
                    int fe_eq_hdr;
                    int nat_eq_hdr;
                    int observer_rc;

                    /* FIX1 side-file read + restore. Even on HW, g_rom_fnv_probe_bound
                     * is guaranteed to be 0 here because the frontend reloaded;
                     * the authoritative probe result lives on disk. */
                    {
                        unsigned int caller_dig31 = (unsigned int)(g_lpl->ctx[3] & 0x7FFFFFFFu);
                        /* FIX2B: pass the current g_lpl->launches so the
                         * observer can cross-check the record's stored
                         * expected_launches. The Lua shell has incremented
                         * this value AFTER the consumer run; a stale side-file
                         * from an EARLIER launch will carry a smaller value
                         * and fail the cross-check. */
                        unsigned int caller_launches = g_lpl->launches;
                        unsigned i;
                        for (i = 0; i < sizeof(g_rom_fnv_probe_persist_observe); i++)
                            ((unsigned char *)&g_rom_fnv_probe_persist_observe)[i] = 0;
                        observer_rc = luaport_rom_fnv_probe_persist_observe(
                            G, D, caller_dig31, caller_launches,
                            g_rom_fnv_probe_persist_scratch,
                            sizeof(g_rom_fnv_probe_persist_scratch),
                            &g_rom_fnv_probe_persist_observe);
                        if (observer_rc == LPROM_FNV_PERSIST_OBS_OK) {
                            g_rom_fnv_probe        = g_rom_fnv_probe_persist_observe.restored;
                            g_rom_fnv_probe_bound  = (g_rom_fnv_probe.status == LPROM_FNV_OK) ? 1 : 0;
                            g_rom_fnv_probe_source = 1 /* side_file */;
                            {
                                int k = 0;
                                while (k < (int)LPL_PATH_MAX - 1 && g_rom_fnv_probe_persist_observe.restored_path[k]) {
                                    g_rom_fnv_probe_path_latch[k] = g_rom_fnv_probe_persist_observe.restored_path[k];
                                    k++;
                                }
                                g_rom_fnv_probe_path_latch[k] = 0;
                            }
                        }
                    }

                    frontend_fnv  = g_rom_fnv_probe_bound ? g_rom_fnv_probe.fnv32 : 0u;
                    native_id_fnv = er->expected_rom_fnv32;
                    header_fnv    = er->observed_rom_fnv32;

                    /* FIX1 path_match init: explicit 0 when not bound (was 1 by
                     * default -- cosmetic Check A bug that reported path_match=1
                     * with path='' when bound=0). */
                    path_match = 0;
                    if (g_rom_fnv_probe_bound) {
                        path_match = 1;
                        for (int k = 0; k < (int)LPL_PATH_MAX; k++) {
                            if (g_rom_fnv_probe_path_latch[k] != g_lpl->path[k]) { path_match = 0; break; }
                            if (!g_rom_fnv_probe_path_latch[k]) break;
                        }
                    }

                    fe_eq_nat  = (frontend_fnv == native_id_fnv);
                    fe_eq_hdr  = (frontend_fnv == header_fnv);
                    nat_eq_hdr = (native_id_fnv == header_fnv);

                    if (!g_rom_fnv_probe_bound) {
                        /* Side-file lookup refined the status. FIX2 adds
                         * the guard-missing / guard-corrupt / guard-mismatch
                         * statuses so an operator reading the banner can
                         * distinguish "no ARM at all" from "ARM main-record
                         * written but guard never committed" from "stale
                         * side-file with a mismatched freshness lock". */
                        if (observer_rc == LPROM_FNV_PERSIST_OBS_NOT_FOUND)
                            status = "UNAVAILABLE_PROBE_SIDEFILE_MISSING";
                        else if (observer_rc == LPROM_FNV_PERSIST_OBS_STALE)
                            status = "UNAVAILABLE_PROBE_STALE";
                        else if (observer_rc == LPROM_FNV_PERSIST_OBS_FORMAT_INVALID
                              || observer_rc == LPROM_FNV_PERSIST_OBS_BODY_CORRUPT)
                            status = "UNAVAILABLE_PROBE_CORRUPT";
                        else if (observer_rc == LPROM_FNV_PERSIST_OBS_GUARD_MISSING)
                            status = "UNAVAILABLE_PROBE_GUARD_MISSING";
                        else if (observer_rc == LPROM_FNV_PERSIST_OBS_GUARD_CORRUPT)
                            status = "UNAVAILABLE_PROBE_GUARD_CORRUPT";
                        else if (observer_rc == LPROM_FNV_PERSIST_OBS_GUARD_MISMATCH)
                            status = "UNAVAILABLE_PROBE_GUARD_MISMATCH";
                        else if (observer_rc == LPROM_FNV_PERSIST_OBS_LAUNCH_MISMATCH)
                            status = "UNAVAILABLE_PROBE_LAUNCH_MISMATCH";
                        else if (observer_rc == LPROM_FNV_PERSIST_OBS_UNAVAILABLE)
                            status = "UNAVAILABLE_PROBE_READ_FAILED";
                        else if (observer_rc == LPROM_FNV_PERSIST_OBS_OK
                              && g_rom_fnv_probe.status != LPROM_FNV_OK)
                            status = "REFUSED_PROBE";
                        else
                            status = "UNAVAILABLE_PROBE_READ_FAILED";
                    } else if (!path_match) {
                        status = "UNAVAILABLE_PATH";
                    } else if (!er->header_parse_valid) {
                        status = "UNAVAILABLE_HDR";
                    } else if (native_id_fnv == 0u) {
                        status = "UNAVAILABLE_NATIVE_ID";
                    } else if (fe_eq_nat && fe_eq_hdr && nat_eq_hdr) {
                        status = "PASS"; three_way_match = 1;
                    } else {
                        status = "INCONCLUSIVE";
                    }

                    probe_source =
                        g_rom_fnv_probe_source == 1 ? "side_file" :
                        g_rom_fnv_probe_source == 2 ? "in_memory_bss" :
                                                      "not_armed";

                    const char *probe_status =
                        g_rom_fnv_probe.status == LPROM_FNV_OK                      ? "OK" :
                        g_rom_fnv_probe.status == LPROM_FNV_UNAVAILABLE_PATH        ? "UNAVAILABLE_PATH" :
                        g_rom_fnv_probe.status == LPROM_FNV_REFUSED_CONTRACT        ? "REFUSED_CONTRACT" :
                        g_rom_fnv_probe.status == LPROM_FNV_REFUSED_SCRATCH         ? "REFUSED_SCRATCH" :
                        g_rom_fnv_probe.status == LPROM_FNV_REFUSED_SYSCALL         ? "REFUSED_SYSCALL" :
                        g_rom_fnv_probe.status == LPROM_FNV_REFUSED_OPEN            ? "REFUSED_OPEN" :
                        g_rom_fnv_probe.status == LPROM_FNV_REFUSED_SEEK            ? "REFUSED_SEEK" :
                        g_rom_fnv_probe.status == LPROM_FNV_REFUSED_SIZE_ZERO       ? "REFUSED_SIZE_ZERO" :
                        g_rom_fnv_probe.status == LPROM_FNV_REFUSED_SIZE_OVERFLOW   ? "REFUSED_SIZE_OVERFLOW" :
                        g_rom_fnv_probe.status == LPROM_FNV_REFUSED_READ_ERROR      ? "REFUSED_READ_ERROR" :
                        g_rom_fnv_probe.status == LPROM_FNV_REFUSED_SHORT_READ      ? "REFUSED_SHORT_READ" :
                                                                                      "NOT_ARMED";
                    const char *observer_status =
                        observer_rc == LPROM_FNV_PERSIST_OBS_OK             ? "OK"              :
                        observer_rc == LPROM_FNV_PERSIST_OBS_INPUT          ? "INPUT"           :
                        observer_rc == LPROM_FNV_PERSIST_OBS_UNAVAILABLE    ? "UNAVAILABLE"     :
                        observer_rc == LPROM_FNV_PERSIST_OBS_NOT_FOUND      ? "NOT_FOUND"       :
                        observer_rc == LPROM_FNV_PERSIST_OBS_FORMAT_INVALID ? "FORMAT_INVALID"  :
                        observer_rc == LPROM_FNV_PERSIST_OBS_BODY_CORRUPT   ? "BODY_CORRUPT"    :
                        observer_rc == LPROM_FNV_PERSIST_OBS_STALE          ? "STALE"           :
                        observer_rc == LPROM_FNV_PERSIST_OBS_GUARD_MISSING  ? "GUARD_MISSING"   :
                        observer_rc == LPROM_FNV_PERSIST_OBS_GUARD_CORRUPT  ? "GUARD_CORRUPT"   :
                        observer_rc == LPROM_FNV_PERSIST_OBS_GUARD_MISMATCH ? "GUARD_MISMATCH"   :
                        observer_rc == LPROM_FNV_PERSIST_OBS_LAUNCH_MISMATCH? "LAUNCH_MISMATCH"  :
                                                                              "UNKNOWN";
                    /* Phase 3D0.5 FIX2C-C three-record banner split (one printf
                     * per UDP datagram; each record independently sized to fit
                     * the proven frontend-side vsnprintf buffer; the prior
                     * single 700+B record truncated at 555 chars mid-field on
                     * HW Check A). Each record below is hosted-validated under
                     * 512 B with worst-case numeric widths + 160-char path. */
                    printf("ROM FNV PROBE: status=%s probe_source=%s"
                           " bound=%d path_match=%d three_way_match=%d"
                           " mirror_write_enabled=0\n",
                           status, probe_source,
                           g_rom_fnv_probe_bound, path_match, three_way_match);
                    printf("ROM FNV PROBE DETAIL: probe_status=%s"
                           " frontend_rom_fnv=0x%08x native_id_rom_fnv=0x%08x header_rom_fnv=0x%08x"
                           " fe_eq_nat=%d fe_eq_hdr=%d nat_eq_hdr=%d"
                           " bytes_hashed=%u file_size=%u"
                           " path='%.160s' mirror_write_enabled=0\n",
                           probe_status,
                           frontend_fnv, native_id_fnv, header_fnv,
                           fe_eq_nat, fe_eq_hdr, nat_eq_hdr,
                           g_rom_fnv_probe.bytes_hashed, g_rom_fnv_probe.file_size,
                           g_rom_fnv_probe_path_latch);
                    {
                        int launch_match = (g_rom_fnv_probe_persist_observe.record_expected_launches ==
                                            g_rom_fnv_probe_persist_observe.caller_current_launches) ? 1 : 0;
                        printf("ROM FNV PROBE FRESHNESS: observer_status=%s"
                               " observer_read_status=%d guard_read_status=%d"
                               " observed_bind_digest31=0x%08x caller_bind_digest31=0x%08x"
                               " record_fresh_nonce_lo=0x%08x record_fresh_nonce_hi=0x%08x"
                               " guard_fresh_nonce_lo=0x%08x guard_fresh_nonce_hi=0x%08x"
                               " guard_bind_digest31=0x%08x"
                               " record_expected_launches=%u caller_current_launches=%u"
                               " launch_match=%d mirror_write_enabled=0\n",
                               observer_status,
                               g_rom_fnv_probe_persist_observe.read_status,
                               g_rom_fnv_probe_persist_observe.guard_read_status,
                               g_rom_fnv_probe_persist_observe.observed_bind_digest31,
                               g_rom_fnv_probe_persist_observe.caller_bind_digest31,
                               g_rom_fnv_probe_persist_observe.record_fresh_nonce_lo,
                               g_rom_fnv_probe_persist_observe.record_fresh_nonce_hi,
                               g_rom_fnv_probe_persist_observe.guard_fresh_nonce_lo,
                               g_rom_fnv_probe_persist_observe.guard_fresh_nonce_hi,
                               g_rom_fnv_probe_persist_observe.guard_bind_digest31,
                               g_rom_fnv_probe_persist_observe.record_expected_launches,
                               g_rom_fnv_probe_persist_observe.caller_current_launches,
                               launch_match);
                    }
#if GUIREV2_REAL_MIRROR_WRITER_IMPL
                    /* --- Phase 3D1 Real-Mirror Writer invocation (optional,
                     * compile-time-off by default; see save_pair_writer_authority.h).
                     *
                     * This block runs ONLY when the frontend is built with
                     * REAL_MIRROR_WRITER=1. Even then, the writer refuses at
                     * step 1 (LPSMW_REFUSE_AUTHORITY) unless
                     * GUIREV2_REAL_MIRROR_WRITER_AUTHORITY=1 AND
                     * GUIREV2_REAL_MIRROR_WRITER_OPERATOR_ACK=1 are ALSO set,
                     * AND the single-use ack side-file at
                     * /luaport_usb/saves/_real_mirror_ack/<universal_id>.one
                     * has been provisioned by the operator for THIS cartridge.
                     * In every default build this block emits ONE line reporting
                     * authority=DISABLED and exits without touching the
                     * filesystem.
                     *
                     * Whitelist (every signal must pass or the writer is NOT called):
                     *   g_lpl->shell_flags has LPL_SF_RETURNED, NOT LPL_SF_BLOCKED,
                     *                      NOT LPL_RF_SILENT; rcode==0
                     *   live.observation_complete == 1
                     *   po.verdict == OBSERVED_IDENTIFIED
                     *   po.identified_classification == CHANGED_BOTH
                     *   po.ambiguous_count == 0 AND po.others_changed == 0
                     *   three_way_match == 1
                     *   er->verdict == LPSME_V_ELIGIBLE
                     *   er->mirror_sav_exists == 0 AND er->mirror_hdr_exists == 0
                     */
                    {
                        int w_clean_return =
                            ((g_lpl->shell_flags & LPL_SF_RETURNED) &&
                             !(g_lpl->shell_flags & LPL_SF_BLOCKED) &&
                             !(g_lpl->res_flags   & LPL_RF_SILENT)  &&
                             (g_lpl->res_ext_status == 0) &&
                             (((g_lpl->res_flags & LPL_RF_WROTE) ? g_lpl->res_session : 0) == 0)) ? 1 : 0;
                        int w_class_both   = (po.identified_classification == LPSSP_C_CHANGED_BOTH) ? 1 : 0;
                        int w_identified   = (po.verdict == LPSSP_V_OBSERVED_IDENTIFIED) ? 1 : 0;
                        int w_unambiguous  = (po.ambiguous_count == 0 && po.others_changed == 0) ? 1 : 0;
                        int w_eligible     = (er->verdict == LPSME_V_ELIGIBLE) ? 1 : 0;
                        int w_no_existing  = (er->mirror_sav_exists == 0 && er->mirror_hdr_exists == 0) ? 1 : 0;
                        int w_whitelist_ok = (w_clean_return && live.observation_complete &&
                                              w_identified && w_class_both && w_unambiguous &&
                                              three_way_match && w_eligible && w_no_existing) ? 1 : 0;

                        if (!w_whitelist_ok) {
                            printf("PHASE 3D1 WRITER: status=SKIP_WHITELIST authority=%s"
                                   " runtime_ack_ok=0 mirror_write_enabled=0 real_mirror_enabled=0"
                                   " clean_return=%d obs_complete=%d identified=%d changed_both=%d"
                                   " unambiguous=%d three_way=%d eligible=%d no_existing=%d\n",
                                   luaport_save_pair_writer_authority_name(),
                                   w_clean_return, live.observation_complete,
                                   w_identified, w_class_both, w_unambiguous,
                                   three_way_match, w_eligible, w_no_existing);
                        } else
#if GUIREV2_REAL_MIRROR_WRITER_AUTHORITY != 0
                        /* R3W MF1 (2026-11-22), writer-ENABLED builds only: after the unchanged R3 whitelist and BEFORE
                         * any /savedata0 read or ack access, the approved-identity + destination gate. It always prints
                         * one PHASE 3D1 GATE record; on a refusal it also prints the WRITER record and the writer is NOT
                         * called (no source read, the single-use ack untouched, nothing on the USB drive changes).
                         * MF1R1 (2026-11-23, D1): the ids are the gate's terminated display copies -- the console
                         * printf ignores "%.16s" precision, and po's 16-byte universal id field has no terminator. */
                        if ((void)luaport_save_pair_mirror_gate(G, D, "gba",
                                 po.identified_universal_id, po.identified_native_id,
                                 er->selected_universal_id, er->selected_native_id,
                                 er->expected_rom_fnv32, er->observed_rom_fnv32,
                                 g_mirror_scratch, sizeof(g_mirror_scratch), &g_mirror_gate),
                            printf("PHASE 3D1 GATE: status=%s approved=(uid=%d nid=%d rom=%d) parent_ok=%d preflight=%s"
                                   " universal_id='%s' native_id='%s' rom_fnv=0x%08x\n",
                                   luaport_save_pair_mirror_gate_status_name(g_mirror_gate.status),
                                   g_mirror_gate.uid_ok, g_mirror_gate.nid_ok, g_mirror_gate.rom_ok,
                                   g_mirror_gate.parent_ok,
                                   g_mirror_gate.preflight_status < 0 ? "NOT_RUN"
                                       : luaport_save_pair_origin_status_name(g_mirror_gate.preflight_status),
                                   g_mirror_gate.universal_id, g_mirror_gate.native_id,
                                   er->observed_rom_fnv32),
                            g_mirror_gate.status != LPSMG_OK) {
                            printf("PHASE 3D1 WRITER: status=%s authority=%s"
                                   " runtime_ack_ok=0 mirror_write_enabled=0 real_mirror_enabled=0\n",
                                   luaport_save_pair_mirror_gate_status_name(g_mirror_gate.status),
                                   luaport_save_pair_writer_authority_name());
                        } else
#endif
                        {
                            /* Read authoritative source bytes via the new
                             * /savedata0 reader. Refuse on any failure. */
                            u32 sav_bytes_read = 0;
                            u32 hdr_bytes_read = 0;
                            int src_sav_rc = luaport_source_savedata0_read(
                                G, D, "gba",
                                er->selected_native_id, ".sav",
                                g_mirror_src_sav, sizeof(g_mirror_src_sav),
                                &sav_bytes_read);
                            int src_hdr_rc = luaport_source_savedata0_read(
                                G, D, "gba",
                                er->selected_native_id, ".hdr",
                                g_mirror_src_hdr, sizeof(g_mirror_src_hdr),
                                &hdr_bytes_read);

                            if (src_sav_rc != LPS_OK || src_hdr_rc != LPS_OK) {
                                printf("PHASE 3D1 WRITER: status=REFUSE_SOURCE_READ authority=%s"
                                       " runtime_ack_ok=0 mirror_write_enabled=0 real_mirror_enabled=0"
                                       " src_sav_rc=%d src_hdr_rc=%d\n",
                                       luaport_save_pair_writer_authority_name(),
                                       src_sav_rc, src_hdr_rc);
                            } else {
                                /* Assemble writer context from in-scope signals. */
                                luaport_save_pair_mirror_ctx_t wctx;
                                unsigned char *pz = (unsigned char *)&wctx;
                                for (unsigned i = 0; i < sizeof(wctx); i++) pz[i] = 0;
                                wctx.clean_return              = 1;
                                wctx.observation_complete      = 1;
                                wctx.session_classified        = 1;
                                wctx.changed_both              = 1;
                                wctx.three_way_match           = 1;
                                wctx.rom_fnv_expected          = er->expected_rom_fnv32;
                                wctx.rom_fnv_observed          = er->observed_rom_fnv32;
                                wctx.lgs1_header_ok            = (er->header_parse_valid &&
                                                                  er->payload_length_match &&
                                                                  er->payload_checksum_match &&
                                                                  er->source_pair_valid) ? 1 : 0;
                                wctx.lgs1_hdr_embedded_pay_fnv = er->hdr_embedded_pay_fnv32;
                                wctx.lgs1_hdr_measured_pay_fnv = luaport_save_pair_mirror_fnv32(
                                                                     g_mirror_src_sav, sav_bytes_read);
                                /* Identity: use the observer-identified ids. */
                                char uid_cstr[17]; char nat_cstr[17];
                                { unsigned i;
                                  for (i = 0; i < 16; i++) uid_cstr[i] = po.identified_universal_id[i];
                                  uid_cstr[16] = 0;
                                  for (i = 0; i < 16; i++) nat_cstr[i] = po.identified_native_id[i];
                                  nat_cstr[16] = 0; }
                                wctx.universal_id              = uid_cstr;
                                wctx.native_id                 = nat_cstr;
                                /* Phase 3D1 FIX2 (2026-11-17): operator-bound generation.
                                 * AUTHORITY=1 real-mirror builds use the compile-time
                                 * constant from save_pair_writer_authority.h (operator-
                                 * approved value, verified at provisioning time). The
                                 * compile-time refusal there guarantees this value is
                                 * nonzero. AUTHORITY=0 diagnostic/HW DRYRUN builds keep
                                 * the pre-FIX2 time-derived fallback so the writer
                                 * reaches step 1 and refuses with REFUSE_AUTHORITY
                                 * (not REFUSE_INPUT at step 0). */
#if GUIREV2_REAL_MIRROR_WRITER_AUTHORITY != 0
                                wctx.generation_id             = luaport_save_pair_writer_expected_generation_id();
#else
                                wctx.generation_id             = ((unsigned long long)plat_time_us()) ^ 0x9E3779B97F4A7C15ULL;
#endif
                                wctx.sav.bytes                 = g_mirror_src_sav;
                                wctx.sav.size                  = sav_bytes_read;
                                wctx.sav.fnv32                 = luaport_save_pair_mirror_fnv32(g_mirror_src_sav, sav_bytes_read);
                                wctx.hdr.bytes                 = g_mirror_src_hdr;
                                wctx.hdr.size                  = hdr_bytes_read;
                                wctx.hdr.fnv32                 = luaport_save_pair_mirror_fnv32(g_mirror_src_hdr, hdr_bytes_read);
                                wctx.revalidation_sav_fnv      = wctx.sav.fnv32;
                                wctx.revalidation_hdr_fnv      = wctx.hdr.fnv32;
                                wctx.operator_ack_token        = luaport_save_pair_writer_expected_ack_token();

                                luaport_save_pair_mirror_result_t wres;
                                int wrc = luaport_save_pair_mirror_write(
                                    G, D, "gba", &wctx,
                                    g_mirror_scratch, sizeof(g_mirror_scratch),
                                    (unsigned long long)plat_time_us(),
                                    &wres);

                                /* PHASE 3D1 WRITER banner (record 1): status + authority + mirror flags */
                                printf("PHASE 3D1 WRITER: status=%s authority=%s"
                                       " runtime_ack_ok=%d mirror_write_enabled=%d real_mirror_enabled=0"
                                       " writer_rc=%d ack_status=%d\n",
                                       luaport_save_pair_mirror_status_name(wres.status),
                                       luaport_save_pair_writer_authority_name(),
                                       (wres.status == LPSMW_OK ? 1 : 0),
                                       (wres.status == LPSMW_OK ? 1 : 0),
                                       wrc, wres.ack_status);
                                /* PHASE 3D1 PREFLIGHT (record 2). Diagnostic FIX1
                                 * (2026-11-17): report NOT_RUN when the writer refused
                                 * before step 7 so the banner does not falsely imply
                                 * READY on a step that never executed. */
                                printf("PHASE 3D1 PREFLIGHT: status=%s dest_dir='%.160s'\n",
                                       wres.preflight_invoked
                                           ? luaport_save_pair_origin_status_name(wres.preflight_status)
                                           : "NOT_RUN",
                                       wres.preflight_invoked ? wres.dest_dir : "");
                                /* PHASE 3D1 PUBLISH (record 3) */
                                printf("PHASE 3D1 PUBLISH: write_sav=%d write_hdr=%d write_manifest=%d"
                                       " committed_sav=(bytes=%u fnv=0x%08x)"
                                       " committed_hdr=(bytes=%u fnv=0x%08x)\n",
                                       wres.write_sav_status, wres.write_hdr_status,
                                       wres.write_manifest_status,
                                       wres.committed_sav_bytes, wres.committed_sav_fnv32,
                                       wres.committed_hdr_bytes, wres.committed_hdr_fnv32);
                                /* PHASE 3D1 RESULT (record 4). Diagnostic FIX1
                                 * (2026-11-17): print validate_status=NOT_RUN when
                                 * manifest parse was never reached, and a numeric
                                 * LPSPP_* value only when the step actually ran. */
                                if (wres.pair_validate_invoked) {
                                    printf("PHASE 3D1 RESULT: pair_valid=%d validate_status=%d"
                                           " generation=0x%016llx universal_id='%.16s' native_id='%.16s'"
                                           " mirror_write_enabled=%d\n",
                                           wres.pair_valid, wres.pair_validate_status,
                                           (unsigned long long)wctx.generation_id,
                                           uid_cstr, nat_cstr,
                                           (wres.status == LPSMW_OK ? 1 : 0));
                                } else {
                                    printf("PHASE 3D1 RESULT: pair_valid=%d validate_status=NOT_RUN"
                                           " generation=0x%016llx universal_id='%.16s' native_id='%.16s'"
                                           " mirror_write_enabled=%d\n",
                                           wres.pair_valid,
                                           (unsigned long long)wctx.generation_id,
                                           uid_cstr, nat_cstr,
                                           (wres.status == LPSMW_OK ? 1 : 0));
                                }
                            }
                        }
                    }
#endif /* GUIREV2_REAL_MIRROR_WRITER_IMPL */
/* U1 MIRROR_CORE BEGIN */
#if GUIREV2_MIRROR_CORE
                    /* --- U1 universal save mirror (MIRROR_CORE builds; replaces the R3 writer block above).
                     * Same R3 whitelist, minus "no existing mirror" (the core classifies existing mirrors). Then the
                     * operator policy (data on the drive; absent/invalid = OFF, nothing else is read), the two read-only
                     * /savedata0 reads, the GBA adapter (ROM identity, LGS1, payload revalidation, identity), and ONE
                     * call of the shared core, which creates or updates the two-slot mirror and never writes the newest
                     * valid generation. Every outcome prints its records; nothing is retried. */
                    {
                        int m_clean = ((g_lpl->shell_flags & LPL_SF_RETURNED) && !(g_lpl->shell_flags & LPL_SF_BLOCKED) &&
                                       !(g_lpl->res_flags & LPL_RF_SILENT) && (g_lpl->res_ext_status == 0) &&
                                       (((g_lpl->res_flags & LPL_RF_WROTE) ? g_lpl->res_session : 0) == 0)) ? 1 : 0;
                        int m_ident = (po.verdict == LPSSP_V_OBSERVED_IDENTIFIED) ? 1 : 0;
/* PRC1 G1 BEGIN M5 the U1 call site: a game's first save (NEW) as well as an update (CHANGED_BOTH) */
#if GUIREV2_G1_GBA_FIRST_SAVE
                        int m_both  = (po.identified_classification == LPSSP_C_CHANGED_BOTH ||
                                       po.identified_classification == LPSSP_C_NEW) ? 1 : 0;
#else
/* PRC1 G1 END */
                        int m_both  = (po.identified_classification == LPSSP_C_CHANGED_BOTH) ? 1 : 0;
/* PRC1 G1 BEGIN M5 (end) */
#endif
/* PRC1 G1 END */
                        int m_unamb = (po.ambiguous_count == 0 && po.others_changed == 0) ? 1 : 0;
                        int m_elig  = (er->verdict == LPSME_V_ELIGIBLE) ? 1 : 0;
                        if (!(m_clean && live.observation_complete && m_ident && m_both && m_unamb && three_way_match && m_elig)) {
                            printf("MIRROR WRITER: status=SKIP_WHITELIST clean_return=%d obs_complete=%d identified=%d"
                                   " changed_both=%d unambiguous=%d three_way=%d eligible=%d mirror_exists=%d\n",
                                   m_clean, live.observation_complete, m_ident, m_both, m_unamb, three_way_match, m_elig,
                                   er->mirror_sav_exists);
                        } else {
                            lpmp_read(G, D, &g_mirror_policy);
                            printf("MIRROR POLICY: status=%s mode=%u systems=0x%x epoch=%u allow=%u\n",
                                   lpmp_status_name(g_mirror_policy.status), g_mirror_policy.mode, g_mirror_policy.systems,
                                   g_mirror_policy.epoch, g_mirror_policy.allow_count);
                            if (g_mirror_policy.status != LPMP_OK) {
                                printf("MIRROR WRITER: status=SKIP_POLICY_OFF\n");
                            } else {
                                u32 m_sb = 0, m_hb = 0;
                                int m_s1 = luaport_source_savedata0_read(G, D, "gba", er->selected_native_id, ".sav",
                                                                         g_mirror_src_sav, sizeof(g_mirror_src_sav), &m_sb);
                                int m_s2 = luaport_source_savedata0_read(G, D, "gba", er->selected_native_id, ".hdr",
                                                                         g_mirror_src_hdr, sizeof(g_mirror_src_hdr), &m_hb);
                                lpgma_ids_t m_ids;
                                lpmc_request_t m_req;
                                int m_arc = (m_s1 != LPS_OK || m_s2 != LPS_OK) ? -1 :
                                            luaport_gba_mirror_request(er, po.identified_universal_id, po.identified_native_id,
                                                                       g_mirror_src_sav, m_sb, g_mirror_src_hdr, m_hb, &m_ids, &m_req);
                                if (m_arc < 0) {
                                    printf("MIRROR WRITER: status=REFUSE_SOURCE_READ src_sav_rc=%d src_hdr_rc=%d\n", m_s1, m_s2);
                                } else if (m_arc != LPGMA_OK) {
                                    printf("MIRROR WRITER: status=REFUSE_ADAPTER reason=%s\n", luaport_gba_mirror_status_name(m_arc));
                                } else {
                                    lpmc_result_t *m = &g_mirror_res;
                                    lpmc_commit(G, D, &m_req, &g_mirror_policy, (u64)plat_time_us(),
                                                g_mirror_scratch, sizeof(g_mirror_scratch), m);
                                    printf("MIRROR CLASSIFY: state=%s newest=%d seq=%llu a=(reason=%d v=%u seq=%llu ok=%d)"
                                           " b=(reason=%d v=%u seq=%llu ok=%d) universal_id='%s' native_id='%s'\n",
                                           lpmc_state_name(m->before.state), m->before.newest,
                                           (unsigned long long)m->before.newest_sequence,
                                           m->before.slot[0].reason, m->before.slot[0].version,
                                           (unsigned long long)m->before.slot[0].sequence, m->before.slot[0].committed,
                                           m->before.slot[1].reason, m->before.slot[1].version,
                                           (unsigned long long)m->before.slot[1].sequence, m->before.slot[1].committed,
                                           m_ids.universal_id, m_ids.native_id);
                                    printf("MIRROR COMMIT: status=%s op=%d target=%d seq=%llu gen=0x%016llx epoch=%u"
                                           " member_status=(%d,%d) manifest_status=%d sav=(bytes=%u fnv=0x%08x)"
                                           " hdr=(bytes=%u fnv=0x%08x)\n",
                                           lpmc_status_name(m->status), m->op, m->target, (unsigned long long)m->sequence,
                                           (unsigned long long)m->generation, g_mirror_policy.epoch,
                                           m->member_status[0], m->member_status[1], m->manifest_status,
                                           m->bytes[0], m->fnv[0], m->bytes[1], m->fnv[1]);
                                    printf("MIRROR RESULT: state=%s newest=%d seq=%llu valid=%d\n",
                                           lpmc_state_name(m->after.state), m->after.newest,
                                           (unsigned long long)m->after.newest_sequence,
                                           (m->status == LPMC_OK) ? 1 : 0);
                                }
                            }
                        }
                    }
#endif
/* U1 MIRROR_CORE END */
/* S1 MIRROR_SNES BEGIN */
#if GUIREV2_MIRROR_SNES
                    /* --- S1: SNES adapter of the universal save service. On an SNES return the SAME observer service
                     * (system 1, bound to ctx[3]) identifies the one /savedata0/snes/<8hex>.srm the session changed; then
                     * the SAME operator policy, the SNES adapter (identity, size, bytes = what the observer saw) and ONE call
                     * of the SAME two-slot core (saves/snes/<uid>, saves/snes2/<uid>, member battery.srm). The GBA block
                     * above skips an SNES return (its observer reports the side-file as another system's). Nothing retried. */
                    if (g_lpl->ctx[2] == 1u && g_lpl->ctx[0] == LPL_SYS_SNES) {
                        lpsna_inventory_t si;
                        luaport_save_session_persist_observe_t spo = {0};
                        luaport_snes_save_fingerprints(G, D, g_mirror_src_sav, sizeof(g_mirror_src_sav), g_sessobs_scratch,
                                                       sizeof(g_sessobs_scratch), g_snes_rows, LPSSP_MAX_ENTRIES, &si);
                        if (si.status == LPSNA_INV_OK)
                            luaport_save_session_persist_observe(G, D, LPSNA_SYSTEM_ID, live.before_digest, g_snes_rows, si.count,
                                                                 g_sessobs_scratch, sizeof(g_sessobs_scratch), &spo);
                        printf("SNES SAVE OBSERVE: inv=%d rows=%u ignored=%u read_fail=%u status=%d verdict=%d before=%u after=%u"
                               " changed=%u new=%u removed=%u ambiguous=%u others=%u identified='%.16s' class=%d\n",
                               si.status, si.count, si.ignored, si.read_fail, spo.status, spo.verdict, spo.before_count, spo.after_count,
                               spo.changed_count, spo.new_count, spo.removed_count, spo.ambiguous_count, spo.others_changed,
                               spo.identified_native_id, spo.identified_classification);
                        if (spo.reported_rows)
                            printf("SNES SAVE OBSERVE ROW[0]: native_id='%.16s' class=%d before=(%u/0x%08x) after=(%u/0x%08x)\n",
                                   spo.rows[0].native_id, spo.rows[0].classification, spo.rows[0].before_sv0_bytes,
                                   spo.rows[0].before_sv0_fnv32, spo.rows[0].after_sv0_bytes, spo.rows[0].after_sv0_fnv32);
                        int s_clean = ((g_lpl->shell_flags & LPL_SF_RETURNED) && !(g_lpl->shell_flags & LPL_SF_BLOCKED) &&
                                       !(g_lpl->res_flags & LPL_RF_SILENT) && (g_lpl->res_ext_status == 0) &&
                                       (((g_lpl->res_flags & LPL_RF_WROTE) ? g_lpl->res_session : 0) == 0)) ? 1 : 0;
                        int s_obs = (si.status == LPSNA_INV_OK && spo.verdict == LPSSP_V_OBSERVED_IDENTIFIED &&
                                     spo.ambiguous_count == 0 && spo.others_changed == 0) ? 1 : 0;
                        int s_chg = (spo.identified_classification == LPSSP_C_CHANGED_SAV_ONLY ||
                                     spo.identified_classification == LPSSP_C_NEW) ? 1 : 0;
                        if (!(s_clean && live.observation_complete && s_obs && s_chg)) {
                            printf("SNES MIRROR WRITER: status=SKIP_WHITELIST clean_return=%d obs_complete=%d identified=%d changed=%d\n",
                                   s_clean, live.observation_complete, s_obs, s_chg);
                        } else {
                            lpmp_read(G, D, &g_mirror_policy);
                            printf("SNES MIRROR POLICY: status=%s mode=%u systems=0x%x epoch=%u allow=%u\n",
                                   lpmp_status_name(g_mirror_policy.status), g_mirror_policy.mode, g_mirror_policy.systems,
                                   g_mirror_policy.epoch, g_mirror_policy.allow_count);
                            if (g_mirror_policy.status != LPMP_OK) {
                                printf("SNES MIRROR WRITER: status=SKIP_POLICY_OFF\n");
                            } else {
                                char s_nid[17];
                                for (u32 i = 0; i < 16; i++) s_nid[i] = spo.identified_native_id[i];
                                s_nid[16] = 0;
                                u32 s_b = 0;
                                int s_rc = luaport_source_savedata0_read(G, D, LPSNA_SYSTEM, s_nid, ".srm", g_mirror_src_sav,
                                                                         sizeof(g_mirror_src_sav), &s_b);
                                lpsna_ids_t s_ids;
                                lpmc_request_t s_req;
                                int s_arc = (s_rc != LPS_OK) ? -1 : luaport_snes_mirror_request(&spo, g_mirror_src_sav, s_b, &s_ids, &s_req);
                                if (s_arc < 0) {
                                    printf("SNES MIRROR WRITER: status=REFUSE_SOURCE_READ src_rc=%d\n", s_rc);
                                } else if (s_arc != LPSNA_OK) {
                                    printf("SNES MIRROR WRITER: status=REFUSE_ADAPTER reason=%s\n", luaport_snes_mirror_status_name(s_arc));
                                } else {
                                    lpmc_result_t *m = &g_mirror_res;
                                    lpmc_commit(G, D, &s_req, &g_mirror_policy, (u64)plat_time_us(),
                                                g_mirror_scratch, sizeof(g_mirror_scratch), m);
                                    printf("SNES MIRROR CLASSIFY: state=%s newest=%d seq=%llu a=(reason=%d v=%u seq=%llu ok=%d)"
                                           " b=(reason=%d v=%u seq=%llu ok=%d) universal_id='%s' native_id='%s'\n",
                                           lpmc_state_name(m->before.state), m->before.newest,
                                           (unsigned long long)m->before.newest_sequence,
                                           m->before.slot[0].reason, m->before.slot[0].version,
                                           (unsigned long long)m->before.slot[0].sequence, m->before.slot[0].committed,
                                           m->before.slot[1].reason, m->before.slot[1].version,
                                           (unsigned long long)m->before.slot[1].sequence, m->before.slot[1].committed,
                                           s_ids.universal_id, s_ids.native_id);
                                    printf("SNES MIRROR COMMIT: status=%s op=%d target=%d seq=%llu gen=0x%016llx epoch=%u"
                                           " member_status=%d manifest_status=%d srm=(bytes=%u fnv=0x%08x)\n",
                                           lpmc_status_name(m->status), m->op, m->target, (unsigned long long)m->sequence,
                                           (unsigned long long)m->generation, g_mirror_policy.epoch,
                                           m->member_status[0], m->manifest_status, m->bytes[0], m->fnv[0]);
                                    printf("SNES MIRROR RESULT: state=%s newest=%d seq=%llu valid=%d\n",
                                           lpmc_state_name(m->after.state), m->after.newest,
                                           (unsigned long long)m->after.newest_sequence, (m->status == LPMC_OK) ? 1 : 0);
                                }
                            }
                        }
                    }
#endif
/* S1 MIRROR_SNES END */
                    /* Session-binding safety: clear the in-memory latch AFTER the
                     * banner emits so a subsequent iteration without a fresh arm
                     * cannot observe stale data. The side-file stays on disk; a
                     * stale bind_digest31 will catch it on the next launch. */
                    g_rom_fnv_probe_bound  = 0;
                    g_rom_fnv_probe_source = 0;
                }
#endif
            }
#else
            printf("SAVE MIRROR ELIGIBILITY: disabled in this build (GUIREV2_GBA_SAVE_MIRROR_ELIGIBILITY=0)\n");
#endif
            }
#else
            printf("GBA SAVE SESSION PERSIST OBSERVE: disabled in this build (GUIREV2_GBA_SAVE_SESSION_PERSIST=0)\n");
#endif
        }
#else
        printf("GBA SAVE SESSION LIVE: disabled in this build (GUIREV2_GBA_SAVE_SESSION_LIVE=0)\n");
        printf("GBA SAVE SESSION PERSIST OBSERVE: disabled in this build (GUIREV2_GBA_SAVE_SESSION_LIVE=0)\n");
        printf("SAVE MIRROR ELIGIBILITY: disabled in this build (GUIREV2_GBA_SAVE_SESSION_LIVE=0)\n");
#endif
/* V1_C4 BEGIN (S4) */
#if GUIREV2_V1C4_S4
        /* V1_C4 S4: the first USB copy of the GBA / SNES save the consumer handed over at launch-block offset 0x340
         * (save_first_copy.c: it acts only on a GBA / SNES return, with the clean-return test of the U1 / S1 / PS1 / N64
         * blocks). Runs AFTER the U1 and S1 blocks, so a save they just backed up is a SKIP_UNCHANGED. Off (no USB
         * access at all) without the operator policy. */
        _Static_assert(LPL_SYS_GBA == LPGMA_SYSTEM_ID && LPL_SYS_SNES == LPSNA_SYSTEM_ID, "S4: system ids");
        luaport_first_copy_run(G, D, g_lpl, &g_mirror_policy, (u64)plat_time_us(), g_mirror_src_sav,
                               sizeof(g_mirror_src_sav), g_mirror_src_hdr, sizeof(g_mirror_src_hdr), g_mirror_scratch,
                               sizeof(g_mirror_scratch), &g_mirror_res);
#endif
/* V1_C4 END */
        if (resume_page >= 0 && page_plate) {  /* REV3.15g3a: bake the page plate HERE, behind the black start-up, not inside the first frame (the two 28 ms return frames of G2) */
            u64 tb = plat_time_us();
            g_bake_job.plate = page_plate; g_bake_job.hero_plate = hero_plate; g_bake_job.bg = bgcache; g_bake_job.cr = &g_consumers[resume_page];
            g_bake_job.brand = g_art[resume_page]; g_bake_job.n_games = g_lib.n_games;
            bake_job_run(0); plate_ci = resume_page;
            printf("PERF: page plate baked for %s during start-up on the return path in %lu us\n", g_consumers[resume_page].name, (unsigned long)(plat_time_us() - tb));
        }
    }
/* S1P1 FE INVENTORY BEGIN */
#if GUIREV2_S1_FE_INVENTORY
    {   /* S1P1 change 1: the SNES launch-time fingerprints, taken HERE at frontend entry instead of in the Play frame. This
         * runs after the return-side observer has used g_snes_rows for the session that just ended, so the rows are the
         * state the next launch starts from: only the SNES consumer writes /savedata0/snes, and it is not running while
         * this image is. The same adapter and the same buffers as the Play-frame inventory. A failed inventory leaves the
         * cache invalid, and the Play arm then takes its own inventory exactly as before. */
#if GUIREV2_S1_ARM_TIMING
        lpsna_timing_now = plat_time_us;
#endif
        u64 tfi = plat_time_us();
        luaport_snes_save_fingerprints(G, D, g_mirror_src_sav, sizeof(g_mirror_src_sav), g_sessobs_scratch,
                                       sizeof(g_sessobs_scratch), g_snes_rows, LPSSP_MAX_ENTRIES, &g_snes_fe_inv);
        g_snes_fe_t = plat_time_us();
        g_snes_fe_valid = (g_snes_fe_inv.status == LPSNA_INV_OK) ? 1 : 0;
        printf("SNES FE INVENTORY: %s inv=%d rows=%u ignored=%u read_fail=%u us=%u\n", g_snes_fe_valid ? "OK" : "INVALID",
               g_snes_fe_inv.status, g_snes_fe_inv.count, g_snes_fe_inv.ignored, g_snes_fe_inv.read_fail,
               (unsigned)(g_snes_fe_t - tfi));
#if GUIREV2_S1_ARM_TIMING
        s1t_print_inv("FE", g_snes_fe_inv.status, &lpsna_timing);
#endif
    }
#endif
/* S1P1 FE INVENTORY END */

    for (;;) {
        u64 t_frame0 = plat_time_us();
        uint32_t t_ms = (uint32_t)((t_frame0 - t_start_us) / 1000);

        btn.prev = btn.curr;
        plat_pad_read(&pad);
        if (auto_on) {                         /* G5 harness: real input wins and ends the harness; otherwise the scripted word */
            if (pad.buttons) { auto_on = 0; g_lpl->auto_flags |= LPL_AUTO_F_CANCELLED; printf("AUTO: real pad input 0x%08x -- harness CANCELLED, the operator has the frontend\n", (unsigned)pad.buttons); }
            else { pad.buttons = auto_next; auto_next = 0; }
        }
        btn.curr = pad.buttons;
        if (!input_armed) { if (pad.buttons == 0) { input_armed = 1; printf("PLAY: pad released after the game -- input live\n"); } btn.curr = 0; }   /* REV3.14g1 */
/* FABLE V1 BEGIN F1 input: every new press restarts the hold-repeat timer */
#if GUIREV2_FABLE_V1
        /* nav_pressed() keeps ONE hold timer and used to start it only when it saw the press itself. A press whose first
           frame was taken through edge_pressed() (the GRAPHICS row's Down, Up into the action column ...) left the timer
           at an older press, so the next frame read as "held for a long time" and repeated at once: Down from the
           Render Resolution chip landed on Play and stepped past it one frame later. The timer now starts here. */
        if (btn.curr & ~btn.prev) btn.held_since_us = btn.last_fire_us = t_frame0;
#endif
/* FABLE V1 END */
        /* REV3.18 Stage 1: menu-driven Exit LUAp0rt lands here one frame after
           the user presses Exit on the kind-1 modal. The break takes the same
           path the AUTO-harness chord takes. */
        if (g_exit_luaport_requested) break;
        /* The chord is still the AUTO harness's only exit path (and the only
           operator escape hatch when auto_halt is set), so keep the break for
           those cases. A plain user press on the frontend is no-op per
           operator spec -- the menu button is the only user-visible exit. */
        if ((btn.curr & PAD_CHORD) == PAD_CHORD && (auto_on || auto_halt)) break;
        if (launch_phase == 1) {               /* REV3.15g3a ARM: the pop starts on a cover that has finished arriving (or on the fallback box / after LAUNCH_ARM_MS) */
            int ba = 256; const asset_img_t *bxr = art_image(page_ci, GA(&g_lib, lib_fc), ARTC_BX, &ba);
            int has = artc_has(page_ci, GA(&g_lib, lib_fc)->key, ARTC_BX);
            if (!has || (bxr && ba >= 256) || t_ms - launch_t0 >= LAUNCH_ARM_MS) {
                launch_phase = 2; pop_t0 = t_ms;
                if (g_launch_pcm) { g_confirm_slot.pcm = g_launch_pcm; g_confirm_slot.frames = LFX_SND_FRAMES; }
                amix_play(AMIX_SFX_CONFIRM);   /* the launch sound, on the very frame the pop begins */
                printf("PLAY: t+%u ms POP + launch sound (cover %s)\n", (unsigned)(t_ms - launch_t0), !has ? "= fallback box" : (bxr && ba >= 256) ? "ready" : "still arriving -- not waited for");
            }
        }
        if (launch_phase == 2) {               /* REV3.15g3a POP: two parameters into the existing case renderer; the splash plate bakes meanwhile */
            uint32_t pd = t_ms - pop_t0; int p = pd >= LAUNCH_POP_MS ? 256 : (int)(pd * 256u / LAUNCH_POP_MS);
            g_launch_pop_q8 = 256 + ((gui_ease_out_back(p) * 31) >> 8);            /* 1.00 -> 1.12 with a slight overshoot (C3: was 1.10) */
            g_launch_glow_q8 = p;
            g_launch_focus_q8 = smoother_q8(p);                                      /* C3: everything but the selected case recedes (C4R2: smootherstep, no abrupt start) */
            g_launch_pop_ms = (int)pd;
            /* page_plate && plate_ci == page_ci: the page is being drawn from its baked plate, so nothing reads bgcache
               while the loader writes the splash into it. Without a plate the page's background IS bgcache, and the bake
               waits for the render-thread fallback below (which goes straight to the fade, never back through the page). */
            if (!splash_posted && shadow && bgcache && page_plate && plate_ci == page_ci && hero_jb < 0 && artc_job_done()) {
                g_splash_job.fb.pixels = bgcache; g_splash_job.fb.w = SCR_W; g_splash_job.fb.h = SCR_H; g_splash_job.fb.pitch = SCR_W;   /* the dashboard backdrop cache is idle on a page */
                g_splash_job.tx.text = lfx_text_cb; g_splash_job.tx.text_w = lfx_textw_cb; g_splash_job.tx.line_h = lfx_lineh_cb;
                g_splash_job.tx.kind_title = TK_TITLE; g_splash_job.tx.kind_ui = TK_UI;
                __atomic_store_n(&g_splash_done, 0, __ATOMIC_RELEASE);
                if (artc_post_job(splash_job_run, 0)) splash_posted = 1;
            }
            if (pd >= LAUNCH_POP_MS) {
                if (!shadow || !bgcache) { lperf_report(t_ms - launch_t0); do_launch = 1; break; }   /* no frozen frame / no plate to bake into: the REV3.14g1 black handoff */
                if (!splash_posted && pd >= LAUNCH_POP_MS + 100u) {                /* the loader never came free: bake here, while the picture is static at the top of the pop */
                    u64 tb = plat_time_us();
                    g_splash_job.fb.pixels = bgcache; g_splash_job.fb.w = SCR_W; g_splash_job.fb.h = SCR_H; g_splash_job.fb.pitch = SCR_W;
                    g_splash_job.tx.text = lfx_text_cb; g_splash_job.tx.text_w = lfx_textw_cb; g_splash_job.tx.line_h = lfx_lineh_cb;
                    g_splash_job.tx.kind_title = TK_TITLE; g_splash_job.tx.kind_ui = TK_UI;
                    splash_job_run(0); splash_posted = 2;
                    printf("PLAY: splash plate baked on the render thread in %lu us (loader busy)\n", (unsigned long)(plat_time_us() - tb));
                }
                if (splash_posted && __atomic_load_n(&g_splash_done, __ATOMIC_ACQUIRE)) {
                    launch_phase = 3; fade_t0 = t_ms;
                    printf("PLAY: t+%u ms FADE to the splash (plate baked on the %s)\n", (unsigned)(t_ms - launch_t0), splash_posted == 1 ? "loader thread" : "render thread");
                }
            }
        }
        if (resume_page >= 0) {                /* REV3.14g1: reopen the page the game was launched from, through the existing page fade-in */
            fs.consumer_idx = resume_page; page_ci = resume_page; trans = TR_TO_PAGE; trans_t0 = t_ms - TR_PULSE_MS; bake_posted = 0; resume_page = -1;
        }

        /* ---- transition bookkeeping ---- */
        uint32_t tr_dt = t_ms - trans_t0;
        if (trans == TR_TO_PAGE) {
            if (!bake_posted && screen == SCR_DASH && page_plate && plate_ci != page_ci && tr_dt < TR_PULSE_MS && artc_job_done()) {   /* REV3.12l: the job slot was busy at the press (default-box bake): post now */
                g_bake_job.plate = page_plate; g_bake_job.hero_plate = hero_plate; g_bake_job.bg = bgcache; g_bake_job.cr = &g_consumers[page_ci];
                g_bake_job.brand = g_art[page_ci]; g_bake_job.n_games = g_lib.n_games;
                bake_posted = artc_post_job(bake_job_run, 0); bake_t0 = plat_time_us();
            }
            if (tr_dt >= TR_PULSE_MS && screen == SCR_DASH && bake_posted && !artc_job_done()) { /* wait (rare) */ }
            else if (tr_dt >= TR_PULSE_MS && screen == SCR_DASH) {
                if (ps.diag_on) printf("UI: diagnostics overlay OFF (reset on page entry)\n");
                screen = SCR_PAGE; ps.region = PG_FLOW; ps.diag_on = 0; ps.menu_idx = 0; ps.action_idx = 0;
                lib_fc = lib_fc_by[page_ci]; if (lib_fc >= g_lib.n_games) lib_fc = 0;
/* FABLE V1 BEGIN F2 sounds: the page appears without a second sound (the welcome began at the press) */
#if GUIREV2_FABLE_V1
                flow_off_q8 = 0;
#else
/* FABLE V1 END */
                flow_off_q8 = 0; amix_play(AMIX_SFX_WHOOSH);
/* FABLE V1 BEGIN F2 sounds: the page appears without a second sound (the welcome began at the press) (end) */
#endif
/* FABLE V1 END */
                if (page_plate && plate_ci != page_ci) {
                    u64 t0 = plat_time_us();
                    if (bake_posted) printf("PERF: page plate baked for %s on the loader thread (%lu us before the switch)\n", g_consumers[page_ci].name, (unsigned long)(t0 - bake_t0));
                    else { g_bake_job.plate = page_plate; g_bake_job.hero_plate = hero_plate; g_bake_job.bg = bgcache; g_bake_job.cr = &g_consumers[page_ci]; g_bake_job.brand = g_art[page_ci]; g_bake_job.n_games = g_lib.n_games;
                           bake_job_run(0); printf("PERF: page plate baked for %s synchronously in %lu us\n", g_consumers[page_ci].name, (unsigned long)(plat_time_us() - t0)); }
                    plate_ci = page_ci; bake_posted = 0;
                    hero_cur = 0; hero_fading = 0; hero_stale = 0; hero_show = 0; hero_gen++;   /* REV3.12r: any pipeline step in flight is dropped */
                }
            }
            if (tr_dt >= TR_IN_MS) trans = TR_NONE;
        } else if (trans == TR_TO_DASH) {
            if (tr_dt >= TR_OUT_MS) {
                screen = SCR_DASH; fs.region = REG_PICKER; fs.t_enter_ms = t_ms; trans = TR_NONE;
                if (hero_fading || hero_stale) { hero_fading = 0; hero_stale = 0; hero_cur = 0; hero_show = 0; hero_gen++; printf("PERF: hero crossfade retired at the dashboard switch (the next page entry starts from the plain plate)\n"); }   /* REV3.12n: no stale crossfade, no bake on re-entry */
            }
        }
        int input_ok = (trans == TR_NONE) && !launch_req;

        if (auto_on) {                         /* G5 harness planner: decide the ONE press for the next frame */
            if (auto_cool) auto_cool--;
            else if (input_ok && t_ms >= g_lpl->auto_dwell_ms) {
                u32 press = 0;
                if (auto_halt) {
                    press = PAD_CHORD;
                    printf("AUTO: stopped by a fail-safe (flags 0x%x) after %u launches -- pressing the exit chord (operator-exit path, close probe follows)\n", (unsigned)g_lpl->auto_flags, (unsigned)g_lpl->auto_done);
                } else if (g_lpl->auto_done >= g_lpl->auto_cycles) {
                    press = PAD_CHORD; g_lpl->auto_flags |= LPL_AUTO_F_FINISHED;
                    printf("AUTO: %u/%u launches done -- pressing the exit chord (operator-exit path, close probe follows)\n", (unsigned)g_lpl->auto_done, (unsigned)g_lpl->auto_cycles);
                } else if (screen == SCR_DASH && fs.region == REG_PICKER) {
                    press = fs.consumer_idx > (int)LPL_SYS_GBA ? PAD_LEFT : fs.consumer_idx < (int)LPL_SYS_GBA ? PAD_RIGHT : PAD_CROSS;
                } else if (screen == SCR_DASH) {
                    press = PAD_CIRCLE;                                                        /* leave the system menu */
                } else if (screen == SCR_PAGE && page_ci != (int)LPL_SYS_GBA) {
                    press = PAD_CIRCLE;                                                        /* wrong page: back to the dashboard */
                } else if (screen == SCR_PAGE && ps.region == PG_FLOW) {
                    if (g_lib.n_games <= 0) {
                        if (g_scan_want < 0) { auto_on = 0; g_lpl->auto_flags |= LPL_AUTO_F_NO_GAMES; printf("AUTO: the GBA page has no games -- harness stopped, nothing launched\n"); }
                    } else {
                        int target = (int)(g_lpl->auto_done % (unsigned)g_lib.n_games);
                        press = lib_fc < target ? PAD_RIGHT : lib_fc > target ? PAD_LEFT : PAD_UP;
                        if (press == PAD_UP) printf("AUTO: game %d/%d selected for launch %u -- opening the actions\n", lib_fc, g_lib.n_games, (unsigned)g_lpl->auto_done + 1u);
                    }
                } else if (screen == SCR_PAGE && ps.region == PG_ACTIONS) {
                    if (ps.action_idx == ACT_PLAY) {
                        s64 live = lpf_avail(G, flexfn);                        /* FAIL-SAFE, live, right before the press */
                        if (live >= 0 && live < (s64)LPL_AUTO_FLEX_FLOOR) {
                            auto_halt = 1; g_lpl->auto_flags |= LPL_AUTO_F_LOW_MEMORY; g_lpl->auto_mem_stop = (unsigned)live;
                            printf("AUTO: STOP (low memory) before launch %u -- %ld B left, floor %u B; Play NOT pressed, exit chord follows\n",
                                   (unsigned)g_lpl->auto_done + 1u, (long)live, (unsigned)LPL_AUTO_FLEX_FLOOR);
                            press = PAD_CIRCLE;                                 /* leave the actions; the chord comes on the next decision */
                        } else {
                            press = PAD_CROSS; g_lpl->auto_done++;
                            printf("AUTO: launch %u/%u -- Play pressed on game %d with %ld B of flexible memory available (the real launch path follows)\n",
                                   (unsigned)g_lpl->auto_done, (unsigned)g_lpl->auto_cycles, lib_fc, (long)live);
                        }
                    } else press = PAD_UP;
                } else if (screen == SCR_PAGE) {
                    press = PAD_CIRCLE;                                                        /* page menu: back to the flow */
                }
                if (press) { auto_next = press; auto_cool = AUTO_COOL_FRAMES; }
            }
        }

        /* ---- UI-01/02/03: the shutdown, a modal or a notice owns the input while shown ----
           REV3.18 Stage 1 ended this block with `continue`, which also skipped rendering and
           presenting -- the root cause of the Exit button never lighting up (UI-01). Now the
           owner consumes the input and the frame renders normally below. */
        int input_eaten = 0;
        if (g_exit.phase != UIX_IDLE) {
            input_eaten = 1;                                                    /* accepted once: no input can start a second exit */
        } else if (g_modal.open) {
            input_eaten = 1;
            u32 ev = 0;
            if (nav_pressed(&btn, PAD_LEFT, t_frame0))  ev |= UI_K_LEFT;
            if (nav_pressed(&btn, PAD_RIGHT, t_frame0)) ev |= UI_K_RIGHT;
            if (edge_pressed(&btn, PAD_CROSS))          ev |= UI_K_CROSS;
            if (edge_pressed(&btn, PAD_CIRCLE))         ev |= UI_K_CIRCLE;
            int kind = g_modal.kind, r = ui_modal_input(&g_modal, ev);
            if (r == UIM_MOVED) amix_play(AMIX_SFX_TICK);
            else if (r == UIM_CANCELLED) amix_play(AMIX_SFX_BACK);
            else if (r == UIM_ACCEPTED) {
                if (ui_exit_begin(&g_exit, kind, t_ms)) {
/* FABLE V1 BEGIN F2 sounds: leaving LUAp0rt */
#if GUIREV2_FABLE_V1
                    amix_play(AMIX_SFX_EXIT);
#else
/* FABLE V1 END */
                    amix_play(AMIX_SFX_CONFIRM);
/* FABLE V1 BEGIN F2 sounds: leaving LUAp0rt (end) */
#endif
/* FABLE V1 END */
                    printf("EXIT: %s accepted at t=%u ms -- animated shutdown begins (favorites flush, audio fade, then the normal lifecycle cleanup)\n",
                           kind == EXK_HOME ? "Exit to PS5 Home" : "Exit LUAp0rt", (unsigned)t_ms);
                } else printf("EXIT: duplicate request ignored (a shutdown is already running)\n");
                ui_modal_close(&g_modal);
            }
        } else if (g_notice.on) {
            /* UI-02: a NEW press dismisses (the press that opened it is never seen again: it is not an edge) */
            if (btn.curr & ~btn.prev) { g_notice.on = 0; amix_play(AMIX_SFX_BACK); input_eaten = 1; }
            else if (t_ms - g_notice.t0 >= 6000u) g_notice.on = 0;
        }

        /* the Recent/Library row: how many cards it shows (same rule as draw_library_strip) */
        int dash_row_cards = g_recent_n > 0 ? g_recent_n : (g_lib.n_games < DASH_ROW_CARDS ? g_lib.n_games : DASH_ROW_CARDS);
        int open_ci = -1, open_idx = 0;                                         /* UI-08: a card or menu row asked to open a game page */
        if (g_fav_resolve) fav_resolve_all();

        if (input_eaten || !input_ok) {
            /* nothing else sees this frame's input */
        } else if (screen == SCR_DASH && fs.region == REG_PICKER) {
            if (nav_pressed(&btn, PAD_RIGHT, t_frame0)) {
                if (fs.consumer_idx + 1 < N_CONSUMERS) {
                    int ci = ++fs.consumer_idx; fs.t_enter_ms = t_ms; amix_play(AMIX_SFX_TICK); fog_impulse(-1, 200);
                    if (!g_lib_meta[ci].roots[0]) {
                        g_lib.n_games = 0; g_lib.n_found = 0; g_lib.dir = 0; g_scan_want = -1;
                    } else if (__atomic_load_n(&g_lib_state[ci], __ATOMIC_ACQUIRE) == LIB_CACHE_READY) {
                        lib_cache_favsync(&g_lib_cache[ci], ci);
                        __builtin_memcpy(&g_lib, &g_lib_cache[ci], sizeof(library_t));
                        g_scan_want = -1;
                        printf("LIB: cache hit for %s (%d games)\n", g_consumers[ci].name, g_lib.n_games);
                    } else {
                        g_lib.n_games = 0; g_lib.n_found = 0; g_lib.dir = 0; g_scan_want = ci;
                    }
                    resolve_art(&g_lib, ci);
                }
            } else if (nav_pressed(&btn, PAD_LEFT, t_frame0)) {
                if (fs.consumer_idx > 0) {
                    int ci = --fs.consumer_idx; fs.t_enter_ms = t_ms; amix_play(AMIX_SFX_TICK); fog_impulse(1, 200);
                    if (!g_lib_meta[ci].roots[0]) {
                        g_lib.n_games = 0; g_lib.n_found = 0; g_lib.dir = 0; g_scan_want = -1;
                    } else if (__atomic_load_n(&g_lib_state[ci], __ATOMIC_ACQUIRE) == LIB_CACHE_READY) {
                        lib_cache_favsync(&g_lib_cache[ci], ci);
                        __builtin_memcpy(&g_lib, &g_lib_cache[ci], sizeof(library_t));
                        g_scan_want = -1;
                        printf("LIB: cache hit for %s (%d games)\n", g_consumers[ci].name, g_lib.n_games);
                    } else {
                        g_lib.n_games = 0; g_lib.n_found = 0; g_lib.dir = 0; g_scan_want = ci;
                    }
                    resolve_art(&g_lib, ci);
                }
            } else if (edge_pressed(&btn, PAD_CROSS)) {
                if (fs.consumer_idx < N_CONSUMERS - 1) {
/* FABLE V1 BEGIN F2 sounds: entering a system */
#if GUIREV2_FABLE_V1
                    page_ci = fs.consumer_idx; trans = TR_TO_PAGE; trans_t0 = t_ms; amix_play(AMIX_SFX_ENTER);
#else
/* FABLE V1 END */
                    page_ci = fs.consumer_idx; trans = TR_TO_PAGE; trans_t0 = t_ms; amix_play(AMIX_SFX_CONFIRM);
/* FABLE V1 BEGIN F2 sounds: entering a system (end) */
#endif
/* FABLE V1 END */
                    bake_posted = 0;
                    if (page_plate && plate_ci != page_ci) {           /* bake during the 180 ms pulse, off the render thread */
                        g_bake_job.plate = page_plate; g_bake_job.hero_plate = hero_plate; g_bake_job.bg = bgcache; g_bake_job.cr = &g_consumers[page_ci];
                        g_bake_job.brand = g_art[page_ci]; g_bake_job.n_games = g_lib.n_games;
                        bake_posted = artc_post_job(bake_job_run, 0);
                        bake_t0 = plat_time_us();
                    }
                }
                else { fs.region = REG_SUBMENU; amix_play(AMIX_SFX_CONFIRM); }      /* Settings tile -> system menu */
            } else if (edge_pressed(&btn, PAD_DOWN)) {
                /* UI-08: Down now moves into the card rows (REV3.21 used it as a second "open page" key; X still opens) */
                if (dash_row_cards > 0) { fs.region = REG_LIBRARY; if (fs.library_idx >= dash_row_cards) fs.library_idx = dash_row_cards - 1; if (fs.library_idx < 0) fs.library_idx = 0; }
                else { fs.region = REG_FAVS; if (fs.fav_idx >= g_favs.n) fs.fav_idx = g_favs.n > 0 ? g_favs.n - 1 : 0; }
                amix_play(AMIX_SFX_TICK);
            } else if (edge_pressed(&btn, PAD_R1)) {
                fs.region = REG_SUBMENU; amix_play(AMIX_SFX_CONFIRM);
            }
        } else if (screen == SCR_DASH && fs.region == REG_LIBRARY) {
            if (dash_row_cards <= 0) { fs.region = REG_PICKER; fs.t_enter_ms = t_ms; }
            else if (nav_pressed(&btn, PAD_RIGHT, t_frame0)) { if (fs.library_idx + 1 < dash_row_cards) { fs.library_idx++; amix_play(AMIX_SFX_TICK); } }
            else if (nav_pressed(&btn, PAD_LEFT, t_frame0)) { if (fs.library_idx > 0) { fs.library_idx--; amix_play(AMIX_SFX_TICK); } }
            else if (edge_pressed(&btn, PAD_UP) || edge_pressed(&btn, PAD_CIRCLE)) { fs.region = REG_PICKER; fs.t_enter_ms = t_ms; amix_play(AMIX_SFX_BACK); }
            else if (edge_pressed(&btn, PAD_DOWN)) { fs.region = REG_FAVS; if (fs.fav_idx >= g_favs.n) fs.fav_idx = g_favs.n > 0 ? g_favs.n - 1 : 0; amix_play(AMIX_SFX_TICK); }
            else if (edge_pressed(&btn, PAD_CROSS)) {
                if (g_recent_n > 0) {
                    const recent_t *r = &g_recent[fs.library_idx < g_recent_n ? fs.library_idx : 0];
                    int idx = (r->ci < LIB_CACHE_MAX && __atomic_load_n(&g_lib_state[r->ci], __ATOMIC_ACQUIRE) == LIB_CACHE_READY) ? library_find_key(&g_lib_cache[r->ci], r->key) : -1;
                    if (idx >= 0) { open_ci = r->ci; open_idx = idx; }
                    else { amix_play(AMIX_SFX_TICK); notice_show(t_ms, "This game is not in the library right now", "Its ROM was not found by the last scan (USB disconnected or file renamed?).", 0); }
                } else { open_ci = fs.consumer_idx; open_idx = fs.library_idx; }
            }
        } else if (screen == SCR_DASH && fs.region == REG_FAVS) {
            if (nav_pressed(&btn, PAD_RIGHT, t_frame0)) { if (fs.fav_idx + 1 < g_favs.n) { fs.fav_idx++; amix_play(AMIX_SFX_TICK); } }
            else if (nav_pressed(&btn, PAD_LEFT, t_frame0)) { if (fs.fav_idx > 0) { fs.fav_idx--; amix_play(AMIX_SFX_TICK); } }
            else if (edge_pressed(&btn, PAD_UP)) { if (dash_row_cards > 0) fs.region = REG_LIBRARY; else { fs.region = REG_PICKER; fs.t_enter_ms = t_ms; } amix_play(AMIX_SFX_TICK); }
            else if (edge_pressed(&btn, PAD_CIRCLE)) { fs.region = REG_PICKER; fs.t_enter_ms = t_ms; amix_play(AMIX_SFX_BACK); }
            else if (edge_pressed(&btn, PAD_CROSS) && g_favs.n > 0) {
                int i = fs.fav_idx < g_favs.n ? fs.fav_idx : g_favs.n - 1;
                if (g_fav_idx[i] >= 0) { open_ci = g_favs.e[i].sys; open_idx = g_fav_idx[i]; }
                else {                                                          /* UI-08: missing / disconnected ROM -- honest, nothing launched */
                    char t[120]; snprintf(t, sizeof t, "ROM not found: %s", g_favs.e[i].name);
                    amix_play(AMIX_SFX_TICK);
                    notice_show(t_ms, t, "The favorite is kept, but its file is not in the library right now.", "Reconnect the USB drive or restore the file, then return to the dashboard.");
                }
            }
        } else if (screen == SCR_DASH && fs.region == REG_SUBMENU) {
            int on_audio = (fs.submenu_idx == SUBMENU_AUDIO_ROW);
/* FABLE V1 BEGIN M1 dashboard settings: Down to the next shown row */
#if GUIREV2_FABLE_V1
            if (nav_pressed(&btn, PAD_DOWN, t_frame0) && fv1_sub_step(fs.submenu_idx, 1) != fs.submenu_idx) {
#else
/* FABLE V1 END */
            if (nav_pressed(&btn, PAD_DOWN, t_frame0) && fs.submenu_idx + 1 < N_SUBMENU) {
/* FABLE V1 BEGIN M1 dashboard settings: Down to the next shown row (end) */
#endif
/* FABLE V1 END */
/* FABLE V1 BEGIN M1 dashboard settings: Down (step) */
#if GUIREV2_FABLE_V1
                fs.submenu_idx = fv1_sub_step(fs.submenu_idx, 1); amix_play(AMIX_SFX_TICK);
#else
/* FABLE V1 END */
                fs.submenu_idx++; amix_play(AMIX_SFX_TICK);
/* FABLE V1 BEGIN M1 dashboard settings: Down (step) (end) */
#endif
/* FABLE V1 END */
/* FABLE V1 BEGIN M1 dashboard settings: Up to the previous shown row */
#if GUIREV2_FABLE_V1
            } else if (nav_pressed(&btn, PAD_UP, t_frame0) && fv1_sub_step(fs.submenu_idx, -1) != fs.submenu_idx) {
#else
/* FABLE V1 END */
            } else if (nav_pressed(&btn, PAD_UP, t_frame0) && fs.submenu_idx > 0) {
/* FABLE V1 BEGIN M1 dashboard settings: Up to the previous shown row (end) */
#endif
/* FABLE V1 END */
/* FABLE V1 BEGIN M1 dashboard settings: Up (step) */
#if GUIREV2_FABLE_V1
                fs.submenu_idx = fv1_sub_step(fs.submenu_idx, -1); amix_play(AMIX_SFX_TICK);
#else
/* FABLE V1 END */
                fs.submenu_idx--; amix_play(AMIX_SFX_TICK);
/* FABLE V1 BEGIN M1 dashboard settings: Up (step) (end) */
#endif
/* FABLE V1 END */
            } else if (on_audio && nav_pressed(&btn, PAD_RIGHT, t_frame0)) {
                amix_set_music_vol(amix_music_vol() + 16); amix_play(AMIX_SFX_TICK);
            } else if (on_audio && nav_pressed(&btn, PAD_LEFT, t_frame0)) {
                amix_set_music_vol(amix_music_vol() - 16); amix_play(AMIX_SFX_TICK);
            } else if (on_audio && nav_pressed(&btn, PAD_R2, t_frame0)) {
                amix_set_sfx_vol(amix_sfx_vol() + 16); amix_play(AMIX_SFX_TICK);
            } else if (on_audio && nav_pressed(&btn, PAD_L2, t_frame0)) {
                amix_set_sfx_vol(amix_sfx_vol() - 16); amix_play(AMIX_SFX_TICK);
            } else if (on_audio && edge_pressed(&btn, PAD_CROSS)) {
/* FABLE V1 BEGIN F2 sounds: music mute (dashboard) */
#if GUIREV2_FABLE_V1
                amix_set_music_mute(!amix_music_mute()); amix_play(AMIX_SFX_TOGGLE);
#else
/* FABLE V1 END */
                amix_set_music_mute(!amix_music_mute()); amix_play(AMIX_SFX_CONFIRM);
/* FABLE V1 BEGIN F2 sounds: music mute (dashboard) (end) */
#endif
/* FABLE V1 END */
            } else if (on_audio && edge_pressed(&btn, PAD_SQUARE)) {
/* FABLE V1 BEGIN F2 sounds: sound mute (dashboard) */
#if GUIREV2_FABLE_V1
                int m = !amix_sfx_mute(); if (!m) { amix_set_sfx_mute(0); amix_play(AMIX_SFX_TOGGLE); } else { amix_play(AMIX_SFX_TOGGLE); amix_set_sfx_mute(1); }
#else
/* FABLE V1 END */
                int m = !amix_sfx_mute(); if (!m) { amix_set_sfx_mute(0); amix_play(AMIX_SFX_CONFIRM); } else { amix_play(AMIX_SFX_CONFIRM); amix_set_sfx_mute(1); }
/* FABLE V1 BEGIN F2 sounds: sound mute (dashboard) (end) */
#endif
/* FABLE V1 END */
            } else if (edge_pressed(&btn, PAD_CROSS)) {
                int row = fs.submenu_idx;
                if (row == SUBMENU_BROWSE_ROW) {                                /* open the focused system's page (GBA when Settings is focused) */
                    int ci = fs.consumer_idx < N_CONSUMERS - 1 ? fs.consumer_idx : 0;
                    open_ci = ci; open_idx = lib_fc_by[ci];
                } else if (row == SUBMENU_RETURN_ROW) {                         /* UI-03: Return to Dashboard -- nothing stops, nothing exits */
                    fs.region = REG_PICKER; fs.t_enter_ms = t_ms; amix_play(AMIX_SFX_BACK);
                } else if (row == SUBMENU_EXIT_LUAPORT_ROW) {
                    ui_modal_open(&g_modal, EXK_LUAPORT, t_ms); amix_play(AMIX_SFX_CONFIRM);
                } else if (row == SUBMENU_EXIT_HOME_ROW) {
                    if (g_killapp_ok) { ui_modal_open(&g_modal, EXK_HOME, t_ms); amix_play(AMIX_SFX_CONFIRM); }
                    else {
                        amix_play(AMIX_SFX_TICK);
                        printf("EXIT: Exit to PS5 Home requested -- unavailable: the launch shell reports no killApp in this environment\n");
                        notice_show(t_ms, "Exit to PS5 Home is not available here",
                                    "The launch shell reports no killApp function, so LUAp0rt cannot close the host application.",
                                    "Use Exit LUAp0rt, then close the host application from the PS button menu.");
                    }
                } else amix_play(AMIX_SFX_TICK);                                /* UNAVAILABLE rows: honest no-op */
            } else if (edge_pressed(&btn, PAD_L1) || edge_pressed(&btn, PAD_CIRCLE)) {
                fs.region = REG_PICKER; amix_play(AMIX_SFX_BACK);
            }
        }
        if (open_ci >= 0) {                                                     /* UI-08: open a game's page through the normal transition */
            int ready = !g_lib_meta[open_ci].roots[0] ? 0 : __atomic_load_n(&g_lib_state[open_ci], __ATOMIC_ACQUIRE) == LIB_CACHE_READY;
            if (!ready) { amix_play(AMIX_SFX_TICK); notice_show(t_ms, "That library is still loading", "Try again in a moment.", 0); }
            else {
                if (fs.consumer_idx != open_ci || g_lib.items != g_lib_cache[open_ci].items) {
                    lib_cache_favsync(&g_lib_cache[open_ci], open_ci);
                    fs.consumer_idx = open_ci; __builtin_memcpy(&g_lib, &g_lib_cache[open_ci], sizeof(library_t)); g_scan_want = -1; resolve_art(&g_lib, open_ci);
                }
                if (open_idx < 0 || open_idx >= g_lib.n_games) open_idx = 0;
                lib_fc_by[open_ci] = open_idx;
/* FABLE V1 BEGIN F2 sounds: entering a system from a card or the menu */
#if GUIREV2_FABLE_V1
                page_ci = open_ci; trans = TR_TO_PAGE; trans_t0 = t_ms; amix_play(AMIX_SFX_ENTER); bake_posted = 0;
#else
/* FABLE V1 END */
                page_ci = open_ci; trans = TR_TO_PAGE; trans_t0 = t_ms; amix_play(AMIX_SFX_CONFIRM); bake_posted = 0;
/* FABLE V1 BEGIN F2 sounds: entering a system from a card or the menu (end) */
#endif
/* FABLE V1 END */
                fs.region = REG_PICKER; fs.t_enter_ms = t_ms;
                if (page_plate && plate_ci != page_ci) {
                    g_bake_job.plate = page_plate; g_bake_job.hero_plate = hero_plate; g_bake_job.bg = bgcache; g_bake_job.cr = &g_consumers[page_ci];
                    g_bake_job.brand = g_art[page_ci]; g_bake_job.n_games = g_lib.n_games;
                    bake_posted = artc_post_job(bake_job_run, 0);
                    bake_t0 = plat_time_us();
                }
                printf("UI: opening %s at game %d from the dashboard\n", g_consumers[open_ci].name, open_idx);
            }
        }
        if (input_eaten || !input_ok) {
            /* page input skipped as well */
        } else if (screen == SCR_PAGE) {
            const consumer_row *pc = &g_consumers[page_ci];
            if (ps.region == PG_FLOW) {
                {   /* UI-05: L2 / R2 jump to the previous / next populated alphabetical section. A trigger only counts
                       when no chord partner (L1, R1, the other trigger) is held at the press or joins within
                       UI_JUMP_CONFIRM_MS, so the L1+R1+L2+R2 chord can never turn into a jump. */
                    u32 held = 0, edg = 0;
                    if (btn.curr & PAD_L1) held |= UI_K_L1;
                    if (btn.curr & PAD_R1) held |= UI_K_R1;
                    if (btn.curr & PAD_L2) held |= UI_K_L2;
                    if (btn.curr & PAD_R2) held |= UI_K_R2;
                    if (edge_pressed(&btn, PAD_L2)) edg |= UI_K_L2;
                    if (edge_pressed(&btn, PAD_R2)) edg |= UI_K_R2;
                    int dir = ui_jump_gate(&g_jump, held, edg, t_ms);
                    if (dir && g_lib.n_games > 0) {
                        int ni = ui_alpha_jump(g_lib.bucket_first, g_lib.bucket_count, g_lib.n_games, lib_fc, dir);
                        if (ni != lib_fc) {
                            last_nav_ms = t_ms; if (hero_fading) hero_suspend_req = 1;
                            int d = ni - lib_fc; lib_fc = ni;
                            flow_off_q8 = flow_cur_q8 + (d > 0 ? 512 : -512); if (flow_off_q8 > 512) flow_off_q8 = 512; if (flow_off_q8 < -512) flow_off_q8 = -512;
                            flow_t0_ms = t_ms; amix_play(AMIX_SFX_WHOOSH); fog_impulse(d > 0 ? -1 : 1, 420);
                            printf("UI: section jump %s -> %s (game %d of %d)\n", dir > 0 ? "R2" : "L2",
                                   ui_alpha_label(ui_alpha_bucket_of_index(g_lib.bucket_first, g_lib.bucket_count, lib_fc)), lib_fc + 1, g_lib.n_games);
                        } else amix_play(AMIX_SFX_TICK);                     /* already at the first / last section */
                    }
                }
                if (nav_pressed(&btn, PAD_RIGHT, t_frame0) && lib_fc + 1 < g_lib.n_games) {
                    uint32_t gap = t_ms - last_nav_ms; last_nav_ms = t_ms; if (hero_fading) hero_suspend_req = 1;   /* REV3.12o */
                    lib_fc++; flow_off_q8 = flow_cur_q8 + 256; flow_t0_ms = t_ms; if (flow_off_q8 > 512) flow_off_q8 = 512;
                    amix_play(AMIX_SFX_TICK); fog_impulse(-1, gap < 160 ? 420 : gap < 350 ? 320 : 256);
                } else if (nav_pressed(&btn, PAD_LEFT, t_frame0) && lib_fc > 0) {
                    uint32_t gap = t_ms - last_nav_ms; last_nav_ms = t_ms; if (hero_fading) hero_suspend_req = 1;   /* REV3.12o */
                    lib_fc--; flow_off_q8 = flow_cur_q8 - 256; flow_t0_ms = t_ms; if (flow_off_q8 < -512) flow_off_q8 = -512;
                    amix_play(AMIX_SFX_TICK); fog_impulse(1, gap < 160 ? 420 : gap < 350 ? 320 : 256);
                } else if (edge_pressed(&btn, PAD_UP) || (edge_pressed(&btn, PAD_CROSS) && g_lib.n_games > 0)) {
                    ps.region = PG_ACTIONS; ps.action_idx = g_lib.n_games > 0 ? ACT_PLAY : ACT_SETTINGS; amix_play(AMIX_SFX_TICK);
                } else if (edge_pressed(&btn, PAD_R1)) {
                    ps.region = PG_MENU; ps.menu_idx = 0; amix_play(AMIX_SFX_CONFIRM);
                } else if (edge_pressed(&btn, PAD_CIRCLE)) {
/* FABLE V1 BEGIN F2 sounds: back to the dashboard */
#if GUIREV2_FABLE_V1
                    lib_fc_by[page_ci] = lib_fc; trans = TR_TO_DASH; trans_t0 = t_ms; amix_play(AMIX_SFX_HOME); if (hero_fading) printf("PERF: back pressed %u ms into a hero crossfade -> fade-out dims the shelf (opaque path) over the running crossfade\n", (unsigned)(t_ms - hero_t0));
#else
/* FABLE V1 END */
                    lib_fc_by[page_ci] = lib_fc; trans = TR_TO_DASH; trans_t0 = t_ms; amix_play(AMIX_SFX_BACK); if (hero_fading) printf("PERF: back pressed %u ms into a hero crossfade -> fade-out dims the shelf (opaque path) over the running crossfade\n", (unsigned)(t_ms - hero_t0));
/* FABLE V1 BEGIN F2 sounds: back to the dashboard (end) */
#endif
/* FABLE V1 END */
                }
/* N64FE UI BEGIN graphics row: input */
#if GUIREV2_N64_FRONTEND
            } else if (ps.region == PG_ACTIONS && g_lib.n_games > 0 &&
                       fe_gfx_page_input(&btn, t_frame0, (unsigned)page_ci, GA(&g_lib, lib_fc)->key, ps.action_idx == ACT_PLAY)) {
                /* the GRAPHICS row took this frame's input */
#endif
/* N64FE UI END */
            } else if (ps.region == PG_ACTIONS) {
                int have = g_lib.n_games > 0;
                if (have && nav_pressed(&btn, PAD_DOWN, t_frame0)) {
                    if (ps.action_idx + 1 < N_ACTIONS) { ps.action_idx++; amix_play(AMIX_SFX_TICK); }
                    else { ps.region = PG_FLOW; amix_play(AMIX_SFX_TICK); }
                } else if (have && nav_pressed(&btn, PAD_UP, t_frame0) && ps.action_idx > 0) {
                    ps.action_idx--; amix_play(AMIX_SFX_TICK);
                } else if (edge_pressed(&btn, PAD_CROSS)) {
/* FABLE V1 BEGIN F2 sounds: favorite on / off */
#if GUIREV2_FABLE_V1
                    if (ps.action_idx == ACT_FAV && have) { fav_toggle(&g_lib, page_ci, lib_fc, t_ms); amix_play(AMIX_SFX_TOGGLE); }   /* UI-08: persistent */
#else
/* FABLE V1 END */
                    if (ps.action_idx == ACT_FAV && have) { fav_toggle(&g_lib, page_ci, lib_fc, t_ms); amix_play(AMIX_SFX_CONFIRM); }   /* UI-08: persistent */
/* FABLE V1 BEGIN F2 sounds: favorite on / off (end) */
#endif
/* FABLE V1 END */
                    else if (ps.action_idx == ACT_SETTINGS) { ps.region = PG_MENU; ps.menu_idx = 0; amix_play(AMIX_SFX_CONFIRM); }
/* N64FE BACKEND BEGIN Play waits for a graphics-settings write */
#if GUIREV2_N64_FRONTEND
                    else if (ps.action_idx == ACT_PLAY && have && g_play_enabled && g_lpl && !gfx_service(G, D)) {
                        snprintf(play_msg, sizeof play_msg, "saving settings - press Play again"); play_msg_fc = lib_fc; amix_play(AMIX_SFX_TICK);
                        printf("PLAY: deferred -- graphics settings write %s\n", g_gfx_inflight ? "in flight" : "queued");
                    }
#endif
/* N64FE BACKEND END */
                    else if (ps.action_idx == ACT_PLAY && have && g_play_enabled && g_lpl && (g_fav_inflight || g_fav_dirty)) {
                        /* review R2: a favorites write is queued or running on the loader thread. The launch path is
                           hardware-qualified: nothing new runs in front of it and no save-storage write overlaps it,
                           so Play waits for the (short) write instead -- the user presses Play again. */
                        snprintf(play_msg, sizeof play_msg, "saving favorites - press Play again"); play_msg_fc = lib_fc; amix_play(AMIX_SFX_TICK);
                        printf("PLAY: deferred -- favorites write %s\n", g_fav_inflight ? "in flight" : "queued");
                    }
                    else if (ps.action_idx == ACT_PLAY && have && g_play_enabled && g_lpl) {   /* REV3.14g1: Play */
                        char path[320]; int n = 0;
                        /* FIX2C-C fail-closed launch gate (set inside the GBA
                         * ROM-FNV ARM block below; consulted at the launch
                         * commit site). ALLOWED is the default; if ANY ARM
                         * invalidation, write, verification, or binding step
                         * refuses, this flag flips and blocks launch_req. */
                        int fix2c_c_arm_refused = 0;
                        const char *fix2c_c_gate_reason = "ALLOW";
                        int fix2c_c_gate_decision = 0;
                        if (library_game_path(GE(&g_lib, lib_fc), path, sizeof(path))) while (path[n]) n++;
                        if (n == 0 || n + 1 > 256) {             /* the consumer opens paths of at most 255 characters; refuse rather than truncate */
                            snprintf(play_msg, sizeof play_msg, "file name too long to launch"); play_msg_fc = lib_fc; amix_play(AMIX_SFX_TICK);
                        } else {
                            for (int k = 0; k <= n; k++) g_lpl->path[k] = path[k];
                            game_title(GE(&g_lib, lib_fc), GA(&g_lib, lib_fc), g_lpl->title, (int)LPL_TITLE_MAX);
                            g_lpl->action = LPL_ACT_LAUNCH; g_lpl->system = (unsigned)page_ci;
                            g_lpl->ctx[0] = (unsigned)page_ci; g_lpl->ctx[1] = (unsigned)lib_fc; g_lpl->ctx[2] = 1u; g_lpl->ctx[3] = 0u;
/* N64FE BACKEND BEGIN launch request: graphics settings + save-id slot */
#if GUIREV2_N64_FRONTEND
                            g_lpl->req_flags = (g_lpl->req_flags & 0xFFu & ~0x2u) | fe_gfx_req_flags((unsigned)page_ci, GA(&g_lib, lib_fc)->key);
                            ((unsigned char *)g_lpl)[LPL_OFF_CONS_SAVE_ID] = 0;
                            if (fe_gfx_caps((unsigned)page_ci)) {
                                struct fe_gfx gq = fe_gfx_get((unsigned)page_ci, GA(&g_lib, lib_fc)->key);
                                if (page_ci == (int)FE_GFX_SYS_PS1) g_lpl->reserved0[0] = gq.intscale ? 0u : 1u;   /* PS1: Integer Off = the ZOOM1 picture */
/* PRC1 G2 BEGIN SNES: Integer Off = the ZOOM1 WIDE 6x5 picture; the consumer reads reserved0[1] at its start */
#if GUIREV2_G2_SNES_GFX
                                if (page_ci == (int)FE_GFX_SYS_SNES) g_lpl->reserved0[1] = gq.intscale ? 0u : 1u;
#endif
/* PRC1 G2 END */
                                printf("PLAY: graphics: internal resolution %s, integer scaling %s (request flags 0x%X)\n",
                                       fe_gfx_res_name(gq.res), fe_gfx_intscale_name(gq.intscale), g_lpl->req_flags);
                            }
#endif
/* N64FE BACKEND END */
#if GUIREV2_GBA_SAVE_SESSION_LIVE
                            /* PHASE 3B0 arm: stash a 31-bit before-digest with the
                             * sentinel bit into ctx[3]. The frontend-owned "reserved"
                             * ctx[3] slot is cleared one line above; we overwrite it
                             * only when this boot's Phase-1 inventory is valid, so a
                             * build without inventory, or a Phase-1 that failed, leaves
                             * ctx[3]=0 and the next image reports NOT_ARMED. */
/* PS1 FRONTEND BEGIN */
#if GUIREV2_PS1_FRONTEND
/* N64FE BACKEND BEGIN GBA live observer: not for N64 */
#if GUIREV2_N64_FRONTEND
/* PRC1 G1 BEGIN M3 live arm: also with an empty before-inventory */
#if GUIREV2_G1_GBA_FIRST_SAVE
                            if ((g_live_inv_valid || g_live_inv_absent) && page_ci != 2 && page_ci != 3)
#else
/* PRC1 G1 END */
                            if (g_live_inv_valid && page_ci != 2 && page_ci != 3)
/* PRC1 G1 BEGIN M3 live arm (end) */
#endif
/* PRC1 G1 END */
#else
/* N64FE BACKEND END */
                            if (g_live_inv_valid && page_ci != 2)
/* N64FE BACKEND BEGIN GBA live observer: not for N64 (end) */
#endif
/* N64FE BACKEND END */
                                (void)luaport_gba_save_session_live_arm(g_lpl, &g_live_inv);
                            if (page_ci == 2) printf("PLAY: PS1 launch -- GBA save observer not armed\n");
/* N64FE BACKEND BEGIN GBA live observer: N64 note */
#if GUIREV2_N64_FRONTEND
                            if (page_ci == 3) printf("PLAY: N64 launch -- GBA save observer not armed\n");
#endif
/* N64FE BACKEND END */
#else
/* PS1 FRONTEND END */
                            if (g_live_inv_valid)
                                (void)luaport_gba_save_session_live_arm(g_lpl, &g_live_inv);
/* PS1 FRONTEND BEGIN */
#endif
/* PS1 FRONTEND END */
#if GUIREV2_GBA_SAVE_SESSION_PERSIST
                            /* PHASE 3B1 arm: AFTER the 3B0 arm (which stamped ctx[3]
                             * with the sentinel), persist per-row fingerprints to the
                             * side-file. The side-file binds its before_digest31 to
                             * ctx[3]'s payload so observe can detect a stale file from
                             * a previous arm. Failure here (USB down / write refused)
                             * is non-fatal: Phase 3B0 observation still works. */
/* S1 MIRROR_SNES BEGIN */
#if GUIREV2_MIRROR_SNES
                            /* S1: an SNES launch arms the SAME universal observer with SNES rows (system 1) instead of GBA
                             * rows, bound to the same ctx[3] digest; GBA launches take the unchanged branch below. When no
                             * valid SNES binding can be armed, the side-file is removed so the return cannot match an
                             * older arm (the return then reports NOT_FOUND and skips). */
                            if (page_ci == (int)LPL_SYS_SNES) {
                                lpsna_inventory_t si;
                                luaport_save_session_persist_arm_t pa = {0};
                                unsigned int digest31 = (unsigned int)(g_lpl->ctx[3] & 0x7FFFFFFFu);
                                unsigned long long pnonce = (unsigned long long)plat_time_us();
/* S1T1 ARM TIMING BEGIN */
#if GUIREV2_S1_ARM_TIMING
                                lpsna_timing_now = plat_time_us;
#endif
/* S1T1 ARM TIMING END */
/* S1P1 FE INVENTORY BEGIN */
#if GUIREV2_S1_FE_INVENTORY
                                if (g_snes_fe_valid) {   /* S1P1 change 1: the rows taken at frontend entry -- no /savedata0 I/O here */
                                    si = g_snes_fe_inv;
                                    printf("SNES FE INVENTORY USED: rows=%u age_ms=%u\n", si.count, (unsigned)((plat_time_us() - g_snes_fe_t) / 1000u));
                                } else
#endif
/* S1P1 FE INVENTORY END */
                                luaport_snes_save_fingerprints(G, D, g_mirror_src_sav, sizeof(g_mirror_src_sav), g_sessobs_scratch,
                                                               sizeof(g_sessobs_scratch), g_snes_rows, LPSSP_MAX_ENTRIES, &si);
/* S1T1 ARM TIMING BEGIN */
#if GUIREV2_S1_ARM_TIMING
                                lpsna_timing_t s1t_inv1 = lpsna_timing;
                                u64 s1t_a = plat_time_us();
#endif
/* S1T1 ARM TIMING END */
                                int par = (!g_live_inv_valid || si.status != LPSNA_INV_OK) ? LPSSP_ARM_INPUT :
                                          luaport_save_session_persist_arm(G, D, LPSNA_SYSTEM_ID, digest31, pnonce, g_snes_rows, si.count,
                                                                           g_sessobs_scratch, sizeof(g_sessobs_scratch), &pa);
/* S1T1 ARM TIMING BEGIN */
#if GUIREV2_S1_ARM_TIMING
                                u64 s1t_b = plat_time_us();
#endif
/* S1T1 ARM TIMING END */
                                int pul = (par == LPSSP_ARM_OK) ? 0 :
                                          luaport_save_unlink_reserved(G, D, "_sessobs", "0000000000000000", "current.bin");
/* S1T1 ARM TIMING BEGIN */
#if GUIREV2_S1_ARM_TIMING
                                /* warm second pass, read-only, AFTER the arm is complete: the rows it writes are no longer used at
                                 * this launch (the return rebuilds them in the next image). Separates cold first access from
                                 * per-call cost in this frame. */
                                u64 s1t_c = plat_time_us();
                                lpsna_inventory_t s1t_si2;
                                luaport_snes_save_fingerprints(G, D, g_mirror_src_sav, sizeof(g_mirror_src_sav), g_sessobs_scratch,
                                                               sizeof(g_sessobs_scratch), g_snes_rows, LPSSP_MAX_ENTRIES, &s1t_si2);
                                u64 s1t_d = plat_time_us();
#endif
/* S1T1 ARM TIMING END */
                                printf("SNES SAVE SESSION PERSIST ARM: %s inv=%d rows=%u ignored=%u read_fail=%u digest31=0x%08x"
                                       " nonce_lo=0x%08x bytes=%u save_status=%d unlink_rc=%d\n",
                                       par == LPSSP_ARM_OK ? "OK" : par == LPSSP_ARM_UNAVAILABLE ? "UNAVAILABLE" :
                                       par == LPSSP_ARM_WRITE_FAILED ? "WRITE_FAILED" : "INPUT",
                                       si.status, si.count, si.ignored, si.read_fail, digest31,
                                       (unsigned int)(pnonce & 0xFFFFFFFFu), pa.serialized_bytes, pa.save_status, pul);
/* S1T1 ARM TIMING BEGIN */
#if GUIREV2_S1_ARM_TIMING
                                printf("SNES ARM TIMING: pre=%u inv1=%u arm_write=%u unlink=%u inv2=%u block=%u inv2_status=%d inv2_rows=%u (us)\n",
                                       (unsigned)(pnonce - t_frame0), (unsigned)(s1t_a - pnonce), (unsigned)(s1t_b - s1t_a),
                                       (unsigned)(s1t_c - s1t_b), (unsigned)(s1t_d - s1t_c), (unsigned)(s1t_d - pnonce),
                                       s1t_si2.status, s1t_si2.count);
                                s1t_print_inv("INV1", si.status, &s1t_inv1);
                                s1t_print_inv("INV2", s1t_si2.status, &lpsna_timing);
#endif
/* S1T1 ARM TIMING END */
                            } else
#endif
/* S1 MIRROR_SNES END */
/* PS1 FRONTEND BEGIN */
#if GUIREV2_PS1_FRONTEND
/* N64FE BACKEND BEGIN GBA persist observer: not for N64 */
#if GUIREV2_N64_FRONTEND
/* PRC1 G1 BEGIN M4 persist arm: also with an empty before-inventory */
#if GUIREV2_G1_GBA_FIRST_SAVE
                            if ((g_live_inv_valid || g_live_inv_absent) && page_ci != 2 && page_ci != 3) {
#else
/* PRC1 G1 END */
                            if (g_live_inv_valid && page_ci != 2 && page_ci != 3) {
/* PRC1 G1 BEGIN M4 persist arm (end) */
#endif
/* PRC1 G1 END */
#else
/* N64FE BACKEND END */
                            if (g_live_inv_valid && page_ci != 2) {
/* N64FE BACKEND BEGIN GBA persist observer: not for N64 (end) */
#endif
/* N64FE BACKEND END */
                                luaport_save_session_persist_arm_t pa = {0};
#else
/* PS1 FRONTEND END */
                            if (g_live_inv_valid) {
                                luaport_save_session_persist_arm_t pa = {0};
/* PS1 FRONTEND BEGIN */
#endif
/* PS1 FRONTEND END */
                                unsigned int digest31 = (unsigned int)(g_lpl->ctx[3] & 0x7FFFFFFFu);
                                unsigned long long pnonce = (unsigned long long)plat_time_us();
                                int par = luaport_gba_save_session_persist_arm(
                                    G, D,
                                    digest31, pnonce,
                                    &g_live_inv,
                                    g_sessobs_scratch, sizeof(g_sessobs_scratch),
                                    &pa);
                                printf("GBA SAVE SESSION PERSIST ARM: %s"
                                       " digest31=0x%08x nonce_lo=0x%08x count=%u"
                                       " bytes=%u save_status=%d path=%.160s\n",
                                       par == LPSSP_ARM_OK           ? "OK"           :
                                       par == LPSSP_ARM_UNAVAILABLE  ? "UNAVAILABLE"  :
                                       par == LPSSP_ARM_WRITE_FAILED ? "WRITE_FAILED" :
                                                                       "INPUT",
                                       digest31,
                                       (unsigned int)(pnonce & 0xFFFFFFFFu),
                                       pa.entry_count, pa.serialized_bytes,
                                       pa.save_status, pa.path);
                            }
#endif
#endif
#if GUIREV2_GBA_SAVE_MIRROR_ROM_FNV_PROBE
                            /* Phase 3D0.5 FIX1 arm: compute the independent
                             * frontend-side ROM-FNV32 BEFORE the consumer sees the
                             * ROM, THEN persist the result to a reserved-label
                             * side-file so the return observer survives the
                             * frontend reload. READ-ONLY ROM access; the side-file
                             * write goes through the same save_storage reserved-
                             * label pipeline Phase 3B1 uses for _sessobs. Only
                             * enabled for GBA launches (page_ci == LPL_SYS_GBA). */
                            g_rom_fnv_probe_bound  = 0;
                            g_rom_fnv_probe_source = 0;
                            {
                                unsigned i;
                                for (i = 0; i < sizeof(g_rom_fnv_probe); i++)
                                    ((unsigned char *)&g_rom_fnv_probe)[i] = 0;
                                for (i = 0; i < LPL_PATH_MAX; i++)
                                    g_rom_fnv_probe_path_latch[i] = 0;
                                for (i = 0; i < sizeof(g_rom_fnv_probe_persist_arm); i++)
                                    ((unsigned char *)&g_rom_fnv_probe_persist_arm)[i] = 0;
                            }
                            g_rom_fnv_probe_arm_nonce = (unsigned long long)plat_time_us();
                            if (page_ci == (int)LPL_SYS_GBA) {
                                luaport_rom_fnv_probe_result_t pr = {0};
                                int prc = luaport_gba_rom_fnv_probe(
                                    G, D, g_lpl->path, 1 /* enforce allow-list */,
                                    g_rom_fnv_probe_scratch, sizeof(g_rom_fnv_probe_scratch),
                                    &pr);
                                g_rom_fnv_probe = pr;
                                {
                                    int k = 0;
                                    while (k < (int)LPL_PATH_MAX - 1 && g_lpl->path[k]) {
                                        g_rom_fnv_probe_path_latch[k] = g_lpl->path[k]; k++;
                                    }
                                    g_rom_fnv_probe_path_latch[k] = 0;
                                }
                                g_rom_fnv_probe_bound  = (prc == LPROM_FNV_OK) ? 1 : 0;
                                g_rom_fnv_probe_source = g_rom_fnv_probe_bound ? 2 /* bss */ : 0;
                                printf("ROM FNV PROBE ARM: status=%s file_size=%u"
                                       " bytes_hashed=%u bytes_from_file=%u"
                                       " bytes_from_padding=%u frontend_rom_fnv=0x%08x"
                                       " read_cycles=%u elapsed_us=%u"
                                       " path='%.160s' arm_nonce_lo=0x%08x"
                                       " mirror_write_enabled=0\n",
                                       prc == LPROM_FNV_OK                     ? "OK" :
                                       prc == LPROM_FNV_UNAVAILABLE_PATH       ? "UNAVAILABLE_PATH" :
                                       prc == LPROM_FNV_REFUSED_CONTRACT       ? "REFUSED_CONTRACT" :
                                       prc == LPROM_FNV_REFUSED_SCRATCH        ? "REFUSED_SCRATCH" :
                                       prc == LPROM_FNV_REFUSED_SYSCALL        ? "REFUSED_SYSCALL" :
                                       prc == LPROM_FNV_REFUSED_OPEN           ? "REFUSED_OPEN" :
                                       prc == LPROM_FNV_REFUSED_SEEK           ? "REFUSED_SEEK" :
                                       prc == LPROM_FNV_REFUSED_SIZE_ZERO      ? "REFUSED_SIZE_ZERO" :
                                       prc == LPROM_FNV_REFUSED_SIZE_OVERFLOW  ? "REFUSED_SIZE_OVERFLOW" :
                                       prc == LPROM_FNV_REFUSED_READ_ERROR     ? "REFUSED_READ_ERROR" :
                                       prc == LPROM_FNV_REFUSED_SHORT_READ     ? "REFUSED_SHORT_READ" :
                                                                                 "UNKNOWN",
                                       pr.file_size, pr.bytes_hashed,
                                       pr.bytes_from_file, pr.bytes_from_padding,
                                       pr.fnv32, pr.read_cycles, pr.elapsed_us,
                                       g_rom_fnv_probe_path_latch,
                                       (unsigned)(g_rom_fnv_probe_arm_nonce & 0xFFFFFFFFu));
                                /* FIX1 + FIX2: persist the probe result (regardless
                                 * of probe status) through the two-file freshness-
                                 * lock pipeline. fresh_nonce is this session's
                                 * plat_time_us(); the ARM stamps it into both the
                                 * 320-byte main record AND the 32-byte guard. The
                                 * observer requires both files present with matching
                                 * nonces, which closes the Phase 3D1 audit's finding
                                 * on same-game relaunched with unchanged inventory. */
                                {
                                    unsigned int bind_dig31 = (unsigned int)(g_lpl->ctx[3] & 0x7FFFFFFFu);
                                    unsigned long long save_nonce   = (unsigned long long)plat_time_us();
                                    /* Use a freshly-sampled plat_time_us() for the
                                     * fresh_nonce too so two ARMs in the same
                                     * session (unlikely) still produce distinct
                                     * nonces. */
                                    unsigned long long fresh_nonce  = (unsigned long long)plat_time_us();
                                    /* FIX2B: the Lua shell increments
                                     * `g_lpl->launches` AFTER the consumer runs
                                     * and BEFORE writing the counter into the
                                     * launch block for the next frontend entry.
                                     * At ARM time the block carries the
                                     * PRE-increment value, so the expected
                                     * value the observer will read at return
                                     * is (current + 1). */
                                    unsigned int expected_launches = g_lpl->launches + 1u;
                                    int par = luaport_rom_fnv_probe_persist_arm(
                                        G, D, &pr,
                                        g_rom_fnv_probe_path_latch,
                                        bind_dig31,
                                        (unsigned int)(g_rom_fnv_probe_arm_nonce & 0xFFFFFFFFu),
                                        fresh_nonce,
                                        expected_launches,
                                        g_rom_fnv_probe_persist_scratch,
                                        sizeof(g_rom_fnv_probe_persist_scratch),
                                        save_nonce,
                                        &g_rom_fnv_probe_persist_arm);
                                    printf("ROM FNV PROBE PERSIST ARM: status=%s"
                                           " save_status=%d guard_save_status=%d"
                                           " unlink_main_status=%d unlink_guard_status=%d"
                                           " serialized_bytes=%u body_fnv32=0x%08x"
                                           " guard_fnv32=0x%08x bind_digest31=0x%08x"
                                           " fresh_nonce_lo=0x%08x fresh_nonce_hi=0x%08x"
                                           " path='%.160s' guard_path='%.160s'"
                                           " mirror_write_enabled=0\n",
                                           par == LPROM_FNV_PERSIST_ARM_OK            ? "OK"            :
                                           par == LPROM_FNV_PERSIST_ARM_INPUT         ? "INPUT"         :
                                           par == LPROM_FNV_PERSIST_ARM_UNAVAILABLE   ? "UNAVAILABLE"   :
                                           par == LPROM_FNV_PERSIST_ARM_WRITE_FAILED  ? "WRITE_FAILED"  :
                                           par == LPROM_FNV_PERSIST_ARM_UNLINK_FAILED ? "UNLINK_FAILED" :
                                           par == LPROM_FNV_PERSIST_ARM_GUARD_FAILED  ? "GUARD_FAILED"  :
                                                                                        "UNKNOWN",
                                           g_rom_fnv_probe_persist_arm.save_status,
                                           g_rom_fnv_probe_persist_arm.guard_save_status,
                                           g_rom_fnv_probe_persist_arm.unlink_main_status,
                                           g_rom_fnv_probe_persist_arm.unlink_guard_status,
                                           g_rom_fnv_probe_persist_arm.serialized_bytes,
                                           g_rom_fnv_probe_persist_arm.body_fnv32,
                                           g_rom_fnv_probe_persist_arm.guard_fnv32,
                                           g_rom_fnv_probe_persist_arm.bind_digest31,
                                           g_rom_fnv_probe_persist_arm.fresh_nonce_lo,
                                           g_rom_fnv_probe_persist_arm.fresh_nonce_hi,
                                           g_rom_fnv_probe_persist_arm.path,
                                           g_rom_fnv_probe_persist_arm.guard_path);
                                    /* ============================================================
                                     * Phase 3D0.5 FIX2C-C FAIL-CLOSED LAUNCH GATE
                                     * ============================================================
                                     * A consumer session must not proceed through the ROM-FNV-
                                     * dependent launch path unless the current ARM has (a)
                                     * successfully invalidated any prior pair, (b) durably
                                     * published a fresh main + guard pair, and (c) a readback
                                     * confirms the on-disk record matches what we stamped.
                                     * ANY failure in those three phases refuses the handoff.
                                     * The refuse path reuses the play_msg + no-launch_req
                                     * idiom at main.c:4297-4298: UI stays alive, shell's
                                     * ACTION==1 gate at luaport_shell.lua.in:686 keeps the
                                     * shell loop idle (no consumer entry). Also clears
                                     * g_lpl->action back to 0 so the shell sees an idle
                                     * return, not an orphaned LAUNCH request. */
                                    switch (par) {
                                        case LPROM_FNV_PERSIST_ARM_OK:           break;
                                        case LPROM_FNV_PERSIST_ARM_INPUT:        fix2c_c_arm_refused = 1; fix2c_c_gate_decision = 5; fix2c_c_gate_reason = "REFUSE_ARM_INPUT";       break;
                                        case LPROM_FNV_PERSIST_ARM_UNAVAILABLE:  fix2c_c_arm_refused = 1; fix2c_c_gate_decision = 6; fix2c_c_gate_reason = "REFUSE_ARM_UNAVAILABLE"; break;
                                        case LPROM_FNV_PERSIST_ARM_WRITE_FAILED: fix2c_c_arm_refused = 1; fix2c_c_gate_decision = 3; fix2c_c_gate_reason = "REFUSE_WRITE_MAIN";      break;
                                        case LPROM_FNV_PERSIST_ARM_UNLINK_FAILED:
                                            /* persist invalidation order is guard-first then
                                             * main-second (rom_fnv_probe_persist.c:313-321 vs
                                             * :323-331); the first refusal is the one that
                                             * aborted the arm. */
                                            if (g_rom_fnv_probe_persist_arm.unlink_main_status != 0) {
                                                fix2c_c_arm_refused = 1; fix2c_c_gate_decision = 1; fix2c_c_gate_reason = "REFUSE_UNLINK_MAIN";
                                            } else {
                                                fix2c_c_arm_refused = 1; fix2c_c_gate_decision = 2; fix2c_c_gate_reason = "REFUSE_UNLINK_GUARD";
                                            }
                                            break;
                                        case LPROM_FNV_PERSIST_ARM_GUARD_FAILED: fix2c_c_arm_refused = 1; fix2c_c_gate_decision = 4; fix2c_c_gate_reason = "REFUSE_WRITE_GUARD";     break;
                                        default:                                 fix2c_c_arm_refused = 1; fix2c_c_gate_decision = 6; fix2c_c_gate_reason = "REFUSE_ARM_UNAVAILABLE"; break;
                                    }
                                    unsigned int verify_restored_fnv = 0u;
                                    unsigned int verify_observed_bind = 0u;
                                    unsigned int verify_record_launches = 0u;
                                    int verify_rc = 0;
                                    if (!fix2c_c_arm_refused) {
                                        /* Readback verification against the just-stamped
                                         * expected_launches so LAUNCH_MISMATCH does not falsely
                                         * fire. Every other observer invariant (BODY_CORRUPT,
                                         * GUARD_*, FORMAT_INVALID, NOT_FOUND) re-runs here. */
                                        static luaport_rom_fnv_probe_persist_observe_t verify;
                                        unsigned vi;
                                        for (vi = 0; vi < sizeof(verify); vi++)
                                            ((unsigned char *)&verify)[vi] = 0;
                                        verify_rc = luaport_rom_fnv_probe_persist_observe(
                                            G, D, bind_dig31, expected_launches,
                                            g_rom_fnv_probe_persist_scratch,
                                            sizeof(g_rom_fnv_probe_persist_scratch),
                                            &verify);
                                        verify_restored_fnv    = verify.restored.fnv32;
                                        verify_observed_bind   = verify.observed_bind_digest31;
                                        verify_record_launches = verify.record_expected_launches;
                                        if (verify_rc == LPROM_FNV_PERSIST_OBS_NOT_FOUND ||
                                            verify_rc == LPROM_FNV_PERSIST_OBS_GUARD_MISSING) {
                                            fix2c_c_arm_refused = 1; fix2c_c_gate_decision = 7; fix2c_c_gate_reason = "REFUSE_READBACK_NOT_FOUND";
                                        } else if (verify_rc == LPROM_FNV_PERSIST_OBS_FORMAT_INVALID ||
                                                   verify_rc == LPROM_FNV_PERSIST_OBS_BODY_CORRUPT   ||
                                                   verify_rc == LPROM_FNV_PERSIST_OBS_GUARD_CORRUPT  ||
                                                   verify_rc == LPROM_FNV_PERSIST_OBS_GUARD_MISMATCH) {
                                            fix2c_c_arm_refused = 1; fix2c_c_gate_decision = 8; fix2c_c_gate_reason = "REFUSE_READBACK_CORRUPT";
                                        } else if (verify_rc != LPROM_FNV_PERSIST_OBS_OK) {
                                            fix2c_c_arm_refused = 1; fix2c_c_gate_decision = 9; fix2c_c_gate_reason = "REFUSE_READBACK_MISMATCH";
                                        } else if (verify_restored_fnv != pr.fnv32 ||
                                                   verify_observed_bind != bind_dig31 ||
                                                   verify_record_launches != expected_launches) {
                                            fix2c_c_arm_refused = 1; fix2c_c_gate_decision = 9; fix2c_c_gate_reason = "REFUSE_READBACK_MISMATCH";
                                        }
                                    }
                                    printf("ROM FNV LAUNCH GATE: decision=%s gate_rc=%d"
                                           " arm_status=%d verify_rc=%d"
                                           " stamped_expected_launches=%u bind_digest31=0x%08x"
                                           " verify_restored_fnv=0x%08x pr_fnv=0x%08x"
                                           " verify_observed_bind=0x%08x verify_record_launches=%u"
                                           " mirror_write_enabled=0\n",
                                           fix2c_c_gate_reason, fix2c_c_gate_decision,
                                           par, verify_rc,
                                           expected_launches, bind_dig31,
                                           verify_restored_fnv, pr.fnv32,
                                           verify_observed_bind, verify_record_launches);
                                }
                            } else {
                                printf("ROM FNV PROBE ARM: SKIPPED_NOT_GBA system=%d mirror_write_enabled=0\n", page_ci);
                            }
#endif
                            if (fix2c_c_arm_refused) {
                                /* FIX2C-C refuse path: skip launch_req, un-commit action,
                                 * tell the user, keep the UI responsive. The shell's
                                 * ACTION==1 gate (luaport_shell.lua.in:686) will treat
                                 * this as an idle return; no consumer runs; next entry
                                 * reloads the frontend with g_lpl->launches unchanged;
                                 * stale pair on disk (if any) cannot be observed. */
                                snprintf(play_msg, sizeof play_msg,
                                         "launch refused: GBA save-session preparation failed (%s)",
                                         fix2c_c_gate_reason);
                                play_msg_fc = lib_fc;
                                g_lpl->action = 0;
                                amix_play(AMIX_SFX_TICK);
                                printf("PLAY: launch REFUSED by FIX2C-C gate: system %d (%s), game %d '%s', reason=%s mirror_write_enabled=0\n",
                                       page_ci, pc->name, lib_fc, g_lpl->title, fix2c_c_gate_reason);
                            } else {
                            g_lpl->req_check = lpl_fnv32(g_lpl->path, LPL_PATH_MAX);
                            launch_req = 1; launch_t0 = t_ms; play_msg[0] = 0; launch_phase = 1;   /* REV3.15g3a: the sound now starts with the pop, not with the press */
/* UX2 LOADING IDENTITY BEGIN */
#if GUIREV2_UX2_LOADING_IDENTITY
                            g_splash_job.tx.kind_tile = TK_TILE; g_splash_job.tx.title = g_lpl->title;     /* UX2: what the splash plate will name -- this launch's title */
                            g_splash_job.tx.system = pc->sub; g_splash_job.tx.system_rgb = pc->accent;      /* and its system's own name and accent (any system's row) */
                            printf("PLAY: loading splash names '%s' on %s\n", g_lpl->title, pc->sub);
#endif
/* UX2 LOADING IDENTITY END */
                            printf("PLAY: launch requested: system %d (%s), game %d '%s', path %s\n", page_ci, pc->name, lib_fc, g_lpl->title, g_lpl->path);
                            }
                        }
                    }
                    else amix_play(AMIX_SFX_TICK);              /* Resume (and Play without a launcher) are disabled: honest */
                } else if (edge_pressed(&btn, PAD_CIRCLE) || edge_pressed(&btn, PAD_DOWN)) {
                    ps.region = PG_FLOW; amix_play(AMIX_SFX_BACK);
                }
            } else if (ps.region == PG_MENU) {
                int on_audio = (ps.menu_idx == PM_AUDIO_ROW) && (pc->caps & CAP_AUDIO);
                if (nav_pressed(&btn, PAD_DOWN, t_frame0) && ps.menu_idx + 1 < N_PAGE_MENU) {
/* FABLE V1 BEGIN M1 system menu: Down to the next shown row */
#if GUIREV2_FABLE_V1
                    ps.menu_idx = fv1_pm_step(pc->caps, ps.menu_idx, 1); amix_play(AMIX_SFX_TICK);
#else
/* FABLE V1 END */
                    ps.menu_idx++; amix_play(AMIX_SFX_TICK);
/* FABLE V1 BEGIN M1 system menu: Down to the next shown row (end) */
#endif
/* FABLE V1 END */
                } else if (nav_pressed(&btn, PAD_UP, t_frame0) && ps.menu_idx > 0) {
/* FABLE V1 BEGIN M1 system menu: Up to the previous shown row */
#if GUIREV2_FABLE_V1
                    ps.menu_idx = fv1_pm_step(pc->caps, ps.menu_idx, -1); amix_play(AMIX_SFX_TICK);
#else
/* FABLE V1 END */
                    ps.menu_idx--; amix_play(AMIX_SFX_TICK);
/* FABLE V1 BEGIN M1 system menu: Up to the previous shown row (end) */
#endif
/* FABLE V1 END */
                } else if (on_audio && nav_pressed(&btn, PAD_RIGHT, t_frame0)) {
                    amix_set_music_vol(amix_music_vol() + 16); amix_play(AMIX_SFX_TICK);
                } else if (on_audio && nav_pressed(&btn, PAD_LEFT, t_frame0)) {
                    amix_set_music_vol(amix_music_vol() - 16); amix_play(AMIX_SFX_TICK);
                } else if (on_audio && nav_pressed(&btn, PAD_R2, t_frame0)) {
                    amix_set_sfx_vol(amix_sfx_vol() + 16); amix_play(AMIX_SFX_TICK);
                } else if (on_audio && nav_pressed(&btn, PAD_L2, t_frame0)) {
                    amix_set_sfx_vol(amix_sfx_vol() - 16); amix_play(AMIX_SFX_TICK);
                } else if (on_audio && edge_pressed(&btn, PAD_CROSS)) {
/* FABLE V1 BEGIN F2 sounds: music mute (system menu) */
#if GUIREV2_FABLE_V1
                    amix_set_music_mute(!amix_music_mute()); amix_play(AMIX_SFX_TOGGLE);
#else
/* FABLE V1 END */
                    amix_set_music_mute(!amix_music_mute()); amix_play(AMIX_SFX_CONFIRM);
/* FABLE V1 BEGIN F2 sounds: music mute (system menu) (end) */
#endif
/* FABLE V1 END */
                } else if (on_audio && edge_pressed(&btn, PAD_SQUARE)) {
/* FABLE V1 BEGIN F2 sounds: sound mute (system menu) */
#if GUIREV2_FABLE_V1
                    int m = !amix_sfx_mute(); if (!m) { amix_set_sfx_mute(0); amix_play(AMIX_SFX_TOGGLE); } else { amix_play(AMIX_SFX_TOGGLE); amix_set_sfx_mute(1); }
#else
/* FABLE V1 END */
                    int m = !amix_sfx_mute(); if (!m) { amix_set_sfx_mute(0); amix_play(AMIX_SFX_CONFIRM); } else { amix_play(AMIX_SFX_CONFIRM); amix_set_sfx_mute(1); }
/* FABLE V1 BEGIN F2 sounds: sound mute (system menu) (end) */
#endif
/* FABLE V1 END */
                } else if (edge_pressed(&btn, PAD_CROSS)) {
                    uint32_t cap = g_page_menu[ps.menu_idx].cap;
                    if (!(pc->caps & cap)) amix_play(AMIX_SFX_TICK);                     /* UNAVAILABLE row */
                    else if (cap == CAP_BROWSE) { ps.region = PG_FLOW; amix_play(AMIX_SFX_CONFIRM); }
/* FABLE V1 BEGIN F2 sounds: diagnostics on / off */
#if GUIREV2_FABLE_V1
                    else if (cap == CAP_DIAG) { ps.diag_on = !ps.diag_on; amix_play(AMIX_SFX_TOGGLE); printf("UI: diagnostics overlay %s (menu toggle on the %s page)\n", ps.diag_on ? "ON" : "OFF", pc->name); }
#else
/* FABLE V1 END */
                    else if (cap == CAP_DIAG) { ps.diag_on = !ps.diag_on; amix_play(AMIX_SFX_CONFIRM); printf("UI: diagnostics overlay %s (menu toggle on the %s page)\n", ps.diag_on ? "ON" : "OFF", pc->name); }
/* FABLE V1 BEGIN F2 sounds: diagnostics on / off (end) */
#endif
/* FABLE V1 END */
/* FABLE V1 BEGIN F2 sounds: Return to Dashboard */
#if GUIREV2_FABLE_V1
                    else if (cap == CAP_RETURN) { lib_fc_by[page_ci] = lib_fc; trans = TR_TO_DASH; trans_t0 = t_ms; amix_play(AMIX_SFX_HOME); if (hero_fading) printf("PERF: back pressed %u ms into a hero crossfade -> fade-out dims the shelf (opaque path) over the running crossfade\n", (unsigned)(t_ms - hero_t0)); }
#else
/* FABLE V1 END */
                    else if (cap == CAP_RETURN) { lib_fc_by[page_ci] = lib_fc; trans = TR_TO_DASH; trans_t0 = t_ms; amix_play(AMIX_SFX_BACK); if (hero_fading) printf("PERF: back pressed %u ms into a hero crossfade -> fade-out dims the shelf (opaque path) over the running crossfade\n", (unsigned)(t_ms - hero_t0)); }
/* FABLE V1 BEGIN F2 sounds: Return to Dashboard (end) */
#endif
/* FABLE V1 END */
/* N64FE UI BEGIN page menu: Display / Graphics opens the graphics row */
#if GUIREV2_N64_FRONTEND
                    else if (cap == CAP_DISPLAY && g_lib.n_games > 0 && fe_gfxui_enter(&g_gfxui, (unsigned)page_ci)) { ps.region = PG_ACTIONS; ps.action_idx = ACT_PLAY; amix_play(AMIX_SFX_CONFIRM); }
#endif
/* N64FE UI END */
                    else amix_play(AMIX_SFX_TICK);
                } else if (edge_pressed(&btn, PAD_CIRCLE) || edge_pressed(&btn, PAD_L1)) {
                    ps.region = PG_FLOW; amix_play(AMIX_SFX_BACK);
                }
            }
        }

        if (!(screen == SCR_PAGE && ps.region == PG_FLOW)) g_jump.pending = 0;
        if (!launch_req) fav_service(G, D);                                     /* UI-08: queued favorite writes run as loader-thread jobs */
/* N64FE BACKEND BEGIN graphics settings: write when changed */
#if GUIREV2_N64_FRONTEND
        if (!launch_req) (void)gfx_service(G, D);
#endif
/* N64FE BACKEND END */
        /* ---- REV3.13u1: per-frame async scan poll (~3 instructions when idle) */
        if (g_scan_want >= 0) {
            int sci = g_scan_want;
            int st = __atomic_load_n(&g_lib_state[sci], __ATOMIC_ACQUIRE);
            if (st == LIB_CACHE_READY) {
                lib_cache_favsync(&g_lib_cache[sci], sci);
                __builtin_memcpy(&g_lib, &g_lib_cache[sci], sizeof(library_t));
                resolve_art(&g_lib, sci);
                g_scan_want = -1;
                printf("LIB: cache loaded for %s (%d games)\n", g_consumers[sci].name, g_lib.n_games);
            } else if (st == LIB_CACHE_EMPTY && artc_job_done()) {
                g_scan_job.ci = sci; g_scan_job.G = G; g_scan_job.D = D;
                if (artc_post_job(lib_scan_job, &g_scan_job)) {
                    __atomic_store_n(&g_lib_state[sci], LIB_CACHE_PENDING, __ATOMIC_RELEASE);
                    printf("LIB: scan posted for %s\n", g_consumers[sci].name);
                }
            }
        }

        /* ---- UI-03: drive the shutdown -- real cleanup tasks first, then the fade, then the normal exit path ---- */
        if (g_exit.phase != UIX_IDLE) {
            static int ex_fav, ex_aud, ex_aud_posted;
            if (g_exit.requested == 0) { ex_fav = UIX_TASK_IDLE; ex_aud = UIX_TASK_IDLE; ex_aud_posted = 0; }   /* a fresh sequence */
            if (ex_fav == UIX_TASK_RUNNING && !g_fav_inflight && !g_fav_dirty) {
                ex_fav = !g_fav_failed ? UIX_TASK_OK : g_fav_fail_ack ? UIX_TASK_SKIPPED : UIX_TASK_FAILED;   /* review R5: reported once, never blocks again */
                printf("EXIT: favorites flush %s\n", g_fav_failed ? "FAILED" : "committed");
            }
            if (ex_aud == UIX_TASK_RUNNING) {
                if (!ex_aud_posted && artc_job_done()) {                        /* the launch path's proven audio fade job */
                    g_astop_job.G = G; g_astop_job.D = D; __atomic_store_n(&g_astop_done, 0, __ATOMIC_RELEASE);
                    if (artc_post_job(astop_job_run, 0)) ex_aud_posted = 1;
                }
                if (ex_aud_posted && __atomic_load_n(&g_astop_done, __ATOMIC_ACQUIRE)) { ex_aud = UIX_TASK_OK; printf("EXIT: audio faded out on the loader thread (%lu us)\n", (unsigned long)g_astop_job.us); }
            }
            uint32_t req = 0; int ph = ui_exit_tick(&g_exit, t_ms, ex_fav, ex_aud, &req);
            if (req & UIX_REQ_FAV_FLUSH) {
                if (!g_fav_store) ex_fav = UIX_TASK_SKIPPED;
                else if (g_fav_inflight || g_fav_dirty) ex_fav = UIX_TASK_RUNNING;
                else if (g_fav_failed && !g_fav_fail_ack) { g_fav_dirty = 1; ex_fav = UIX_TASK_RUNNING; }
                else ex_fav = UIX_TASK_SKIPPED;
                printf("EXIT: favorites %s\n", ex_fav == UIX_TASK_RUNNING ? "flush started" : g_fav_store ? "already committed -- no flush needed" : "are session-only -- nothing to save");
            }
            if (req & UIX_REQ_AUDIO_STOP) ex_aud = amix_mode() == AMIX_OFF ? UIX_TASK_SKIPPED : UIX_TASK_RUNNING;
            if (ph == UIX_DONE) {
                g_exit_final_kind = g_exit.kind; g_exit_luaport_requested = 1;
                printf("EXIT: shutdown animation complete after %u ms (favorites task %d, audio task %d) -- leaving the render loop for the lifecycle cleanup\n",
                       (unsigned)(t_ms - g_exit.t0), ex_fav, ex_aud);
            } else if (ph == UIX_ABORT) {
                int audio_gone = ex_aud == UIX_TASK_OK;
                printf("EXIT: ABORTED -- %s; LUAp0rt stays open%s\n", g_exit.why, audio_gone ? " (audio already stopped)" : "");
                if (ex_fav == UIX_TASK_FAILED) g_fav_fail_ack = 1;              /* reported once; the next exit does not block on it */
                notice_show(t_ms, g_exit.why, "Shutdown stopped - LUAp0rt is still running.",
                            audio_gone ? "Audio stays off until LUAp0rt restarts." : "Choose Exit again to close without saving favorites.");
                __builtin_memset(&g_exit, 0, sizeof g_exit);
            }
        }
        dash_scroll = ui_scroll_ease(dash_scroll, (screen == SCR_DASH && fs.region == REG_FAVS) ? DASH_SCROLL_FAVS : 0);
/* N64FE UI BEGIN picker scroll + graphics focus: per frame */
#if GUIREV2_N64_FRONTEND
        fe_ui_frame(screen == SCR_DASH, fs.consumer_idx, screen == SCR_PAGE && ps.region == PG_ACTIONS);
#endif
/* N64FE UI END */
        g_frame = frame_id + 1; g_t_ms = t_ms;
        {   /* glow pulse clock: 2.6 s period, integer sine (anim.c style table would be overkill: Bhaskara inline) */
            uint32_t ph = (uint32_t)((g_t_ms % 2600u) * 1024u / 2600u);           /* 0..1023 */
            int32_t i = (int32_t)(ph & 511), M = 512; int64_t u = (int64_t)i * (M - i);
            int32_t v = (int32_t)((16 * u * 16384) / (5 * (int64_t)M * M - 4 * u));
            g_pulse_q14 = ph < 512 ? v : -v;
        }
        {   /* dominant colours are still computed and eased (diagnostics / future use), but the glow is the fixed cool style */
            uint32_t dt_tgt = g_tile_dom[fs.consumer_idx < 8 ? fs.consumer_idx : 0];
            uint32_t sel_tgt = g_consumers[page_ci].accent & 0x00FFFFFFu;
            if (screen == SCR_PAGE && g_lib.n_games > 0 && lib_fc < g_lib.n_games) { uint32_t dm = artc_dominant(page_ci, g_lib.items[lib_fc].art_key, ARTC_BX); if (dm) sel_tgt = dm; }
            recent_track(screen == SCR_PAGE, page_ci, lib_fc, &g_lib);        /* REV3.12h: browsing recency for the dashboard's Recent Games */
            g_dash_glow = ease_rgb(g_dash_glow, dt_tgt, 40); g_sel_glow = ease_rgb(g_sel_glow, sel_tgt, 32);   /* ~0.3 s ease, never a jump */
            if (((g_dash_glow ^ dt_tgt) & 0xF8F8F8u) == 0) g_dash_glow = dt_tgt;
            if (((g_sel_glow ^ sel_tgt) & 0xF8F8F8u) == 0) g_sel_glow = sel_tgt;
        }
        int idx = (int)(frame_id & 1);
        u32 *pixels = plat_video_get_framebuffer(idx);
        if (!pixels) { frame_id++; continue; }

        /* ---- REV3.15g3a FADE + SPLASH HOLD: nothing of the page is drawn any more ----
         * FADE   the last pop frame is frozen in the shadow buffer and cross-faded with the splash plate, straight
         *        into the framebuffer -- one pass, no background animation, no shelf, no fog.
         * HOLD   the finished splash goes into both framebuffers; the loop waits for the audio fade (running on the
         *        loader thread, so these frames keep presenting) and leaves with buffer 0 on screen. */
        if (launch_phase >= 3) {
            u64 tf0 = plat_time_us();
            const int lp_phase = launch_phase;                                   /* C4: the phase this frame belongs to */
            if (launch_phase == 3) {
                uint32_t fd = t_ms - fade_t0; int a = fd >= LAUNCH_FADE_MS ? 256 : (int)(fd * 256u / LAUNCH_FADE_MS);
                a = fx_reveal_ease(a);                                              /* C4R2: steady front from the first frame (was smoothstep: a slow start) */
                if (!astop_posted && artc_job_done()) {                              /* music fades under the visual fade; the launch sound's tail keeps playing */
                    g_astop_job.G = G; g_astop_job.D = D; __atomic_store_n(&g_astop_done, 0, __ATOMIC_RELEASE);
                    if (artc_post_job(astop_job_run, 0)) astop_posted = 1;
                }
/* S1P1 LOADBAR BEGIN */
#if !GUIREV2_LOADBAR
/* S1P1 LOADBAR END */
                lfx_beam_at((int)fd, (int)LAUNCH_FADE_MS, BEAM_C0, BEAM_C1, &g_beam);    /* C4R3: the beam glides back to the curve's start */
/* S1P1 LOADBAR BEGIN */
#endif
/* S1P1 LOADBAR END */
                launch_fade_frame(pixels, shadow, bgcache, a);                       /* C4R2: descending reveal + the logo landing; still one SSE2 pass */
                if (a >= 256) { launch_phase = 4; splash_fbs = 1; printf("PLAY: t+%u ms SPLASH fully shown\n", (unsigned)(t_ms - launch_t0)); }
            } else {
                fb_copy(pixels, bgcache);
                if (splash_fbs < 2) splash_fbs++;
            }
            /* REV3.17g3b tracer record (C4R3: drawn on EVERY frame -- C4R2 stamped fb0 only, so the beam blinked at
               30 Hz). Phase 3 composes the beam into the plate rows (lfx_arrival_frame); phase 4 stamps the resting
               beam on the plate copy. fb1 is restored pristine by the hand-off memcpy below, as before; trc_last is
               the position on fb0, which the consumer restores from fb1. */
/* S1P1 LOADBAR BEGIN */
#if GUIREV2_LOADBAR
            /* S1P1 change 2: no tracer. The plate carries the loading bar at rest; the record is kept cleared so every
               consumer holds the frontend's last frame unchanged (the G3a path) -- none draws a dot. */
            if (g_lpl) { g_lpl->trc_flags = 0u; g_lpl->trc_magic = 0u; }
#else
/* S1P1 LOADBAR END */
            if (g_lpl) {
                if (g_lpl->trc_magic != LPL_TRACER_MAGIC) {
                    g_lpl->trc_start_us    = plat_time_us();
                    g_lpl->trc_cycle_us    = BEAM_CYCLE_US;
                    g_lpl->trc_path_x[0]   = 480;  g_lpl->trc_path_y[0] = 780;
                    g_lpl->trc_path_x[1]   = 860;  g_lpl->trc_path_y[1] = 620;
                    g_lpl->trc_path_x[2]   = 1060; g_lpl->trc_path_y[2] = 940;
                    g_lpl->trc_path_x[3]   = 1440; g_lpl->trc_path_y[3] = 780;
                    g_lpl->trc_color_start = BEAM_C0;                     /* cyan */
                    g_lpl->trc_color_end   = BEAM_C1;                     /* violet */
                    g_lpl->trc_flags       = LPL_TRACER_F_ACTIVE;
                    g_lpl->trc_magic       = LPL_TRACER_MAGIC;
                }
                int cx, cy;
                if (lp_phase == 3) { cx = g_beam.cx[0]; cy = g_beam.cy[0]; }
                else { lfx_beam_at((int)LAUNCH_FADE_MS, (int)LAUNCH_FADE_MS, BEAM_C0, BEAM_C1, &g_beam); cx = g_beam.cx[0]; cy = g_beam.cy[0];
                       lfx_tracer_stamp(pixels, SCR_W, SCR_H, SCR_W, cx, cy, g_beam.argb[0]); }   /* at rest: exactly the standard stamp */
                if (idx == 0) { g_lpl->trc_last_cx = (unsigned short)cx; g_lpl->trc_last_cy = (unsigned short)cy; }
            }
/* S1P1 LOADBAR BEGIN */
#endif
/* S1P1 LOADBAR END */
            u64 lp_cpu = plat_time_us() - t_frame0;
            { u64 du = plat_time_us() - tf0; if (du > fx_max_us) fx_max_us = du; }
            (void)plat_video_present(idx, frame_id);
            lperf_frame(lp_phase, plat_time_us(), lp_cpu, t_ms);
            frame_id++; fx_frames++;
            if (launch_phase == 4 && splash_fbs >= 2 && idx == 0) {                  /* both buffers hold the splash and buffer 0 is the one on screen */
                if (!astop_posted) {                                                 /* the loader's job slot never came free: fade the music here (blocks ~0.5 s; the splash is already up) */
                    u64 ta = plat_time_us(); amix_stop(G, D); g_astop_job.us = plat_time_us() - ta;
                    astop_posted = 2; __atomic_store_n(&g_astop_done, 1, __ATOMIC_RELEASE);
                }
                if (__atomic_load_n(&g_astop_done, __ATOMIC_ACQUIRE)) {
                    printf("PLAY: t+%u ms audio fade finished (%lu us)\n", (unsigned)(t_ms - launch_t0), (unsigned long)g_astop_job.us);
                    /* REV3.17g3b: at hand-off, fb1 must be pristine splash (no dot)
                       so the consumer can restore under its own ever-moving dot.
                       bgcache already holds the baked plate; copy it into the OTHER
                       buffer (idx^1) via plat_video_get_framebuffer without going
                       through the present-pipeline. The consumer will see fb0 (just
                       stamped) on screen and fb1 as the clean reference. */
                    u32 *fb_pristine = plat_video_get_framebuffer(1);
                    if (fb_pristine) __builtin_memcpy(fb_pristine, bgcache, (u64)SCR_W * SCR_H * 4u);
/* S1P1 LOADBAR BEGIN */
#if GUIREV2_LOADBAR
                    printf("PLAY: splash held for the consumer -- loading bar at rest, no tracer\n");
#else
/* S1P1 LOADBAR END */
                    if (g_lpl) { g_lpl->trc_start_us = plat_time_us() + BEAM_RESUME_US; g_lpl->trc_cycle_us = BEAM_CYCLE_US; }   /* C4R3: the consumer's ping-pong starts where the beam rests */
                    if (g_lpl) printf("PLAY: tracer handed off to consumer -- dot at (%u, %u), cycle %u us, start %llu us\n",
                                      (unsigned)g_lpl->trc_last_cx, (unsigned)g_lpl->trc_last_cy,
                                      (unsigned)g_lpl->trc_cycle_us, (unsigned long long)g_lpl->trc_start_us);
/* S1P1 LOADBAR BEGIN */
#endif
/* S1P1 LOADBAR END */
                    lperf_report(t_ms - launch_t0);                                  /* C4 */
                    do_launch = 1; break;
                }
            }
            continue;
        }
        fb_t fb = { .pixels = shadow ? shadow : pixels, .w = SCR_W, .h = SCR_H, .pitch = SCR_W };

        uint32_t dt = t_ms - fs.t_enter_ms;
        int32_t prog_q8 = (dt >= 260) ? 256 : (int32_t)((dt * 256) / 260);
        int32_t focus_scale = 256 + ((gui_ease_out_back(prog_q8) * 19) >> 8);
        if (trans == TR_TO_PAGE && screen == SCR_DASH) {               /* selection pulse */
            int32_t p = (int32_t)(tr_dt * 256 / TR_PULSE_MS), tri = p < 128 ? p * 2 : (256 - p) * 2;
            focus_scale += (tri * 44) >> 8;
        }
        int32_t off_now = 0;
        if (flow_off_q8) {
            uint32_t fdt = t_ms - flow_t0_ms;
            int32_t p = (fdt >= 220) ? 256 : (int32_t)((fdt * 256) / 220);
            int32_t e = 256 - (((256 - p) * (256 - p)) >> 8);
            off_now = (flow_off_q8 * (256 - e)) >> 8;
            if (p >= 256) flow_off_q8 = 0;
        }
        flow_cur_q8 = off_now;

        const consumer_row *cr = &g_consumers[fs.consumer_idx];
        const consumer_row *pc = &g_consumers[page_ci];
        int page_visible = (screen == SCR_PAGE);
        /* at rest on a page: start from the baked plate (floor glow + right-column
         * body already there); in transitions the bodies slide, so draw them live */
        g_page_baked = (page_visible && page_plate && plate_ci == page_ci);
        u64 t_bg0 = plat_time_us();
        /* hero background: the selected game's plate crossfades in once the flow settles */
        if (g_page_baked && hero_plate && trans == TR_NONE) {
            u64 want = (g_lib.n_games > 0 && flow_off_q8 == 0 && t_ms - last_nav_ms >= HERO_IDLE_MS) ? g_lib.items[lib_fc].art_key : hero_cur;   /* REV3.12o: idle-gated; intermediate selections never start a fade */
            int slot_free = !hero_pipe || (hero_jb < 0 && artc_job_done());         /* REV3.12r: the pipeline needs the loader-thread job slot */
            if (want != hero_cur && !hero_fading && !hero_stale && slot_free && artc_has(page_ci, want, ARTC_HR)) {
                u32 rf; if (artc_get(page_ci, want, ARTC_HR, g_frame, &rf)) { hero_tgt = want; hero_fading = 1; hero_t0 = t_ms; hero_show = 0; printf("PERF: hero crossfade START key=%016llx after %u ms idle (anim tier %d)\n", (unsigned long long)want, (unsigned)(t_ms - last_nav_ms), anim_tier); }
            } else if (want != hero_cur && !hero_fading && !hero_stale && slot_free && !artc_has(page_ci, want, ARTC_HR) && hero_cur) {
                hero_tgt = 0; hero_fading = 1; hero_t0 = t_ms; hero_show = 0;        /* no hero for this game: fade back to the plain plate */
                printf("PERF: hero crossfade START -> plain plate after %u ms idle\n", (unsigned)(t_ms - last_nav_ms));
            }
        }
        int hero_finished_now = 0;
        if (g_page_baked && hero_plate && hero_fading && hero_suspend_req) {       /* REV3.12o: navigation resumed during a crossfade */
            uint32_t hd = t_ms - hero_t0;
            if (hd < 130) { hero_fading = 0; hero_show = 0; hero_gen++; printf("PERF: hero crossfade SUSPENDED at %u ms on navigation -> previous hero restored (plate unchanged)\n", (unsigned)hd); }
            else {                                                                  /* the latest hero was already dominant: keep it, finish the plate off the render thread */
                hero_cur = hero_tgt; hero_fading = 0; hero_stale = 1; hero_stale_t0 = t_ms; hero_stale_frames = 0;
                if (hero_pipe) printf("PERF: hero crossfade SUSPENDED at %u ms on navigation -> latest hero kept (pipelined plate), final plate composed on the loader thread\n", (unsigned)hd);
                else printf("PERF: hero crossfade SUSPENDED at %u ms on navigation -> latest hero kept (store-only), plate finish DEFERRED to the first settled frame\n", (unsigned)hd);
            }
        }
        hero_suspend_req = 0;
        if (hero_pipe && hero_jb >= 0 && artc_job_done()) {                        /* REV3.12r: collect the step the loader thread finished */
            if (hero_job_gen == hero_gen && g_page_baked && hero_plate && (hero_fading || hero_stale)) {
                hero_show = hero_sc[hero_jb];
                if (hero_job_final) {                                                /* final composite: header once, then it IS the hero plate (pointer swap, nothing copied) */
                    fb_t pf = { .pixels = hero_show, .w = SCR_W, .h = HERO_PLATE_ROWS, .pitch = SCR_W };
                    draw_page_header(&pf, pc, g_art[page_ci], g_lib.n_games, 256, 0, 1);
                    hero_sc[hero_jb] = hero_plate; hero_plate = hero_show; hero_show = 0; g_hero_finals++;
                    if (hero_fading) { hero_cur = hero_tgt; hero_fading = 0; }
                    if (hero_stale) { hero_stale = 0; printf("PERF: hero plate finish COMPLETED on the loader thread after %u ms / %u frames (baked)\n", (unsigned)(t_ms - hero_stale_t0), (unsigned)hero_stale_frames); }
                }
            }
            hero_jb = -1;
        }
        if (hero_pipe && g_page_baked && hero_plate && (hero_fading || hero_stale)) {
            uint32_t hd = t_ms - hero_t0; u32 rf;
            if (hero_jb < 0) {                                                       /* post the step for the NEXT frame */
                const asset_img_t *im = 0; int al = 255, fin = 0; uint32_t hdn = hd + 17;
                if (hero_stale) { im = hero_cur ? artc_get(page_ci, hero_cur, ARTC_HR, g_frame, &rf) : 0; fin = 1; }
                else {
                    const asset_img_t *old = hero_cur ? artc_get(page_ci, hero_cur, ARTC_HR, g_frame, &rf) : 0;
                    const asset_img_t *nw  = hero_tgt ? artc_get(page_ci, hero_tgt, ARTC_HR, g_frame, &rf) : 0;
                    if (hdn >= 260) { hdn = 260; fin = 1; }
                    im = hero_step(hdn, old, nw, &al);
                }
                if (!im) {                                                           /* nothing to compose: the step is the plain plate */
                    if (fin) {                                                       /* final state plain (no hero for this game, or the image left the cache): finish now */
                        hero_show = 0; hero_cur = 0;
                        if (hero_stale) printf("PERF: hero plate finish COMPLETED on the loader thread after %u ms / %u frames (plain)\n", (unsigned)(t_ms - hero_stale_t0), (unsigned)hero_stale_frames);
                        hero_fading = 0; hero_stale = 0;
                    }
                } else if (artc_job_done()) {
                    int jb = (hero_show == hero_sc[0]) ? 1 : 0;                      /* never write the plate being shown */
                    g_hero_job.dst = hero_sc[jb]; g_hero_job.plate = page_plate; g_hero_job.im = im; g_hero_job.alpha = al;
                    if (artc_post_job(hero_job_run, 0)) { hero_jb = jb; hero_job_final = fin; hero_job_gen = hero_gen; g_hero_steps++; }
                    else g_hero_holds_busy++;
                } else g_hero_holds_busy++;                                          /* slot busy (default-box bake): hold the shown plate one frame */
            } else g_hero_holds_late++;                                              /* last step not finished within a frame: hold */
        }
        if (hero_pipe && g_page_baked && hero_plate && (hero_fading || hero_stale)) {   /* render thread: ONE plate copy + the header above the hero */
            { const u32 *top = hero_show ? hero_show : (hero_cur ? hero_plate : 0); if (top) hero_rows_copy(fb.pixels, top, page_plate); else fb_copy(fb.pixels, page_plate); }
            draw_page_header(&fb, pc, g_art[page_ci], g_lib.n_games, 256, 0, 1);   /* REV3.12o addendum: the static header lives ABOVE the hero layer */
            if (hero_stale) hero_stale_frames++;
        } else if (!hero_pipe && g_page_baked && hero_plate && hero_fading) {       /* REV3.12q path (pipeline unavailable): compose on the render thread */
            uint32_t hd = t_ms - hero_t0; u32 rf;
            const asset_img_t *old = hero_cur ? artc_get(page_ci, hero_cur, ARTC_HR, g_frame, &rf) : 0;
            const asset_img_t *nw  = hero_tgt ? artc_get(page_ci, hero_tgt, ARTC_HR, g_frame, &rf) : 0;
            const asset_img_t *im = hd < 120 ? old : nw; int al = hd < 120 ? 255 - (int)(hd * 255 / 120) : hd < 260 ? (int)((hd - 120) * 255 / 140) : 255;
            if (im) { hero_compose(&fb, page_plate, im, al); hero_plate_copy_rest(fb.pixels, page_plate, 2 * (int)(im->h > HERO_H ? HERO_H : im->h)); }
            else fb_copy(fb.pixels, page_plate);
            draw_page_header(&fb, pc, g_art[page_ci], g_lib.n_games, 256, 0, 1);
            if (hd >= 260) { region_copy(hero_plate, fb.pixels, HERO_H * 2); hero_cur = hero_tgt; hero_fading = 0; }
        } else if (!hero_pipe && g_page_baked && hero_plate && hero_stale) {        /* REV3.12q path: store-only compose each frame, bake when settled */
            u32 rf; const asset_img_t *nw = hero_cur ? artc_get(page_ci, hero_cur, ARTC_HR, g_frame, &rf) : 0;
            if (nw) { hero_compose(&fb, page_plate, nw, 255); hero_plate_copy_rest(fb.pixels, page_plate, 2 * (int)(nw->h > HERO_H ? HERO_H : nw->h)); }
            else fb_copy(fb.pixels, page_plate);
            draw_page_header(&fb, pc, g_art[page_ci], g_lib.n_games, 256, 0, 1);
            hero_stale_frames++;
            if (flow_off_q8 == 0 && trans == TR_NONE) {
                region_copy(hero_plate, fb.pixels, HERO_H * 2); hero_stale = 0;
                printf("PERF: hero plate finish COMPLETED on a settled frame after %u ms / %u store-only frames (%s)\n", (unsigned)(t_ms - hero_stale_t0), (unsigned)hero_stale_frames, nw ? "baked" : "plain");
            }
        } else if (g_page_baked && hero_plate && hero_cur) { if (!hero_finished_now) hero_rows_copy(fb.pixels, hero_plate, page_plate); }
        else if (g_page_baked) fb_copy(fb.pixels, page_plate);
        else if (bgcache) fb_copy(fb.pixels, bgcache);
        else draw_gradient_fallback(&fb);
        u64 t_bg1 = plat_time_us();

        uint32_t theme = (page_visible || trans == TR_TO_PAGE) ? pc->accent : cr->accent;

        /* animated layer: behind everything; tinted by the focused consumer,
         * quieter under menus (160) and on the page (224) so covers lead */
        anim_set_target(theme & 0x00FFFFFFu,
                        (screen == SCR_DASH && fs.region == REG_SUBMENU) ? 160 : page_visible ? (ps.region == PG_MENU ? 184 : 224) : 256);
        anim_update(t_ms);
        anim_draw(&fb, page_visible ? (anim_tier > 1 ? 1 : anim_tier) : anim_tier);   /* pages: ribbons/stars; the nebula sits behind the hero anyway */
        /* floor fog scene follows the screen; the dip follows the focused base */
        if (page_visible) {
            int spacing = FLOW_G0;
            uint32_t ftint = (g_lib.n_games > 0) ? lerp_rgb_q8(pc->accent, g_lib.items[lib_fc].accent, 96) : pc->accent;
            fog_set_scene(FLOW_FLOOR, FLOW_FLOOR - 80, FLOW_FLOOR + 176, ftint & 0x00FFFFFFu, ps.region == PG_MENU ? 200 : 256);
            fog_set_focus(FLOW_CX + (int)((off_now * spacing) >> 8), flow_off_q8 == 0);
        } else {
            fog_set_scene(596 - dash_scroll, 536 - dash_scroll, 720 - dash_scroll, theme & 0x00FFFFFFu, 150);
/* N64FE UI BEGIN picker scroll: fog focus */
#if GUIREV2_N64_FRONTEND
            fog_set_focus(fe_pick_x(&g_pick, fs.consumer_idx) + TW / 2, prog_q8 >= 256);
#else
/* N64FE UI END */
            fog_set_focus(row_x + fs.consumer_idx * (TW + GAP) + TW / 2, prog_q8 >= 256);
/* N64FE UI BEGIN picker scroll: fog focus (end) */
#endif
/* N64FE UI END */
        }
        fog_update(t_ms);
        u64 t_anim1 = plat_time_us();
        u64 t_tiles0 = t_anim1, t_tiles1 = t_anim1;
        g_fog_us = 0;

        {   /* REV3.14g1: the Play row's state for this frame (same row, same drawing; only its enabled flag and subtext) */
            int can = 0; const char *why = pc->available ? "launch dispatch pending" : "adapter not installed";
/* FABLE FE4 BEGIN F-6 Play row reason */
#if GUIREV2_FE4
            if (fe4_planned(pc)) why = "coming soon";
#endif
/* FABLE FE4 END */
/* PS1 FRONTEND BEGIN */
#if GUIREV2_PS1_FRONTEND
/* N64FE BACKEND BEGIN Play gate: N64 */
#if GUIREV2_N64_FRONTEND
            if (g_lpl && page_ci <= 3 && pc->available) {   /* GBA, SNES, PS1 and N64 (system 3 == LPL_SYS_N64 in the N64 consumer) */
#else
/* N64FE BACKEND END */
            if (g_lpl && page_ci <= 2 && pc->available) {   /* GBA, SNES and PS1 (system 2 == LPL_SYS_PS1 in the PS1 consumer) */
/* N64FE BACKEND BEGIN Play gate: N64 (end) */
#endif
/* N64FE BACKEND END */
#else
/* PS1 FRONTEND END */
            if (g_lpl && page_ci <= (int)LPL_SYS_SNES && pc->available) {   /* SAVE_SNES_V1: GBA and SNES */
/* PS1 FRONTEND BEGIN */
#endif
/* PS1 FRONTEND END */
                if (g_lpl->shell_flags & LPL_SF_BLOCKED) why = "restart LUAp0rt to play again";
                else { can = 1; why = (play_msg[0] && lib_fc == play_msg_fc) ? play_msg : 0; }
            }
            g_play_enabled = can; g_play_why = why;
        }
        if (screen == SCR_PAGE && g_lib.n_games > 0 && flow_off_q8 == 0 && t_ms - last_nav_ms >= 150u)
            library_ensure_size(&g_lib, lib_fc, G, D);                          /* UI-06: one measured size per shown game, never per scanned file */
        if (page_visible) {
            int pa = 256;
            if (trans == TR_TO_PAGE) pa = ease_out_q8((int32_t)((tr_dt - TR_PULSE_MS) * 256 / (TR_IN_MS - TR_PULSE_MS)));
            else if (trans == TR_TO_DASH) pa = 256 - ease_out_q8((int32_t)(tr_dt * 256 / TR_OUT_MS));
            draw_consumer_page(&fb, page_ci, &g_lib, lib_fc, off_now, &ps, g_art[page_ci], &perf, anim_tier, pa);
            if (launch_phase == 2 && g_launch_focus_q8 > 0) {                     /* C4: spotlight parameters; applied by the copy below (no extra pass) */
                g_spot_on = 1; g_spot_half = ((pc->front_w * g_launch_pop_q8) >> 9) + 40; g_spot_depth = (g_launch_focus_q8 * SPOT_DEPTH) >> 8;
                fx_sweep(&g_spot_light, g_launch_pop_ms, (int)LAUNCH_POP_MS, FLOW_FLOOR + 140, SWEEP_GAIN, SWEEP_TAIL, SWEEP_LEAD,
                         FLOW_CX, g_spot_half, SPOT_RAMP, g_spot_depth);       /* C4R2: the descending light, same pass */
            }
        } else {
            const int dy = -dash_scroll;                                       /* UI-08: the dashboard scrolls to show Favorites; the backdrop stays */
            draw_header_dashboard(&fb, dy);
            draw_section_label(&fb, 48, 140 + dy, "Consumers", "Choose a system to play your games", C_BLUE);
            t_tiles0 = plat_time_us();
/* N64FE UI BEGIN picker scroll: the row */
#if GUIREV2_N64_FRONTEND
            fe_draw_picker(&fb, &fs, g_art, TW, TH, row_y, dy, focus_scale);
#else
/* N64FE UI END */
            for (int i = 0; i < N_CONSUMERS; i++) {
                int focused = (fs.region == REG_PICKER && i == fs.consumer_idx);
                if (!focused) { if (g_tile_plate_ok && i < 8) blit_tile_plate(&fb, row_x + i * (TW + GAP), row_y + dy, i); else draw_consumer_tile(&fb, row_x + i * (TW + GAP), row_y + dy, TW, TH, i, &g_consumers[i], g_art[i], 0, 0); }
            }
            if (fs.region == REG_PICKER)
                draw_consumer_tile(&fb, row_x + fs.consumer_idx * (TW + GAP), row_y + dy, TW, TH, fs.consumer_idx, cr, g_art[fs.consumer_idx], 1, focus_scale);
            for (int i = 0; i < N_CONSUMERS; i++) {                            /* glossy floor: mirrored card bases (reads the cached shadow buffer) */
                int rx = row_x + i * (TW + GAP), rw = TW, rb = row_y + TH + dy, ra = 0x5C;
                if (fs.region == REG_PICKER && i == fs.consumer_idx) {
                    int dw = (TW * (focus_scale - 256)) >> 8, dh = (TH * (focus_scale - 256)) >> 8;
                    rx -= dw / 2; rw += dw; rb = row_y - dh / 2 - 10 + TH + dh + dy; ra = 0x84;
                }
/* FABLE FE4 BEGIN F-5 tile reflection follows the tile (build without the N64 picker) */
#if !GUIREV2_FE4
/* FABLE FE4 END */
                draw_reflection(&fb, rx, rw, rb, 40, ra);
/* FABLE FE4 BEGIN F-5 tile reflection follows the tile (build without the N64 picker) (end) */
#else
                fe4_reflection(&fb, rx, rw, rb, 40, ra, 24);
#endif
/* FABLE FE4 END */
            }
/* N64FE UI BEGIN picker scroll: the row (end) */
#endif
/* N64FE UI END */
            t_tiles1 = plat_time_us();
            fog_draw_timed(&fb, anim_tier);                   /* mist at the tile bases */
            int sm_w = 440, sm_y = row_y + TH + 48, sm_h = SCR_H - FOOTER_H - 14 - sm_y, sm_x = fb.w - sm_w - 48;
            draw_library_strip(&fb, 48, sm_y + dy, fb.w - 96, &g_lib, cr, fs.region == REG_LIBRARY ? fs.library_idx : -1);
            draw_favorites_strip(&fb, 48, sm_y + DASH_FAV_DY + dy, fs.region == REG_FAVS ? fs.fav_idx : -1);
            if ((fs.region == REG_PICKER || fs.region == REG_LIBRARY) && !g_modal.open && !g_notice.on && g_exit.phase == UIX_IDLE && trans == TR_NONE) {
                int ca = 256 - dash_scroll * 256 / DASH_SCROLL_FAVS;                 /* C3: shown only while the Favorites row is still below */
                draw_scroll_cue(&fb, fb.h - FOOTER_H, ca, t_ms);
            }
            if (fs.region == REG_SUBMENU) draw_submenu(&fb, sm_x, sm_y, sm_w, sm_h, &fs);
        }
        u64 t_panels1 = plat_time_us();

        /* REV3.18 Stage 1: modal overlay goes LAST so it sits above every other
           dashboard element. State 1 is the confirmation, state 2 is the
           "not enabled" transient notice. */
        {   /* UI-10: the context footer -- only actions that work here, right now */
            int ctx = UIC_DASH_PICKER; uint32_t fl = 0;
            if (g_exit.phase != UIX_IDLE || launch_req) ctx = UIC_EXITING;          /* C3: no controls while a game launches */
            else if (g_modal.open) ctx = UIC_MODAL;
            else if (g_notice.on) ctx = UIC_NOTICE;
            else if (screen == SCR_PAGE) {
                if (ps.region == PG_ACTIONS) ctx = UIC_PAGE_ACTIONS;
                else if (ps.region == PG_MENU) ctx = (ps.menu_idx == PM_AUDIO_ROW && (pc->caps & CAP_AUDIO) && amix_mode() != AMIX_OFF) ? UIC_PAGE_MENU_AUDIO : UIC_PAGE_MENU;
                else {
                    int pop = 0; for (int b = 0; b < LIB_BUCKETS; b++) if (g_lib.bucket_count[b] > 0) pop++;
                    ctx = UIC_PAGE_FLOW; if (g_lib.n_games > 0) fl |= UIC_F_HAS_GAMES; if (pop > 1) fl |= UIC_F_ALPHA;
                }
            } else if (fs.region == REG_SUBMENU) ctx = (fs.submenu_idx == SUBMENU_AUDIO_ROW && amix_mode() != AMIX_OFF) ? UIC_DASH_MENU_AUDIO : UIC_DASH_MENU;
            else if (fs.region == REG_LIBRARY) { ctx = UIC_DASH_ROW; if (dash_row_cards > 0) fl |= UIC_F_ROW_CARDS; }
            else if (fs.region == REG_FAVS) { ctx = UIC_DASH_ROW; if (g_favs.n > 0) fl |= UIC_F_ROW_CARDS; }
            else { ctx = UIC_DASH_PICKER; if (fs.consumer_idx < N_CONSUMERS - 1) fl |= UIC_F_PICKER_SYS; }
            draw_footer(&fb, ctx, fl, t_ms, launch_phase >= 2 ? (g_launch_pop_ms >= 90 ? 0 : 256 - g_launch_pop_ms * 256 / 90) : 256);   /* C4R2: gone within 90 ms (its band pass is not paid for the rest of the pop) */
        }
        draw_modal(&fb, t_ms);                                                  /* UI-01: drawn every frame it is open */
        draw_notice(&fb, t_ms);
        draw_exit_overlay(&fb, t_ms);                                           /* UI-03: above everything, ends in black */

        if (g_spot_on) {                                                         /* C4: copy + spotlight in one SSE2 pass */
            int x0, x1; fx_cols_spot(g_spot_w1, SCR_W, FLOW_CX, g_spot_half, SPOT_RAMP, g_spot_depth, 256, &x0, &x1);
            fx_copy_spot(pixels, shadow ? shadow : pixels, SCR_W, SCR_H, SCR_W, g_spot_w1, x0, x1, &g_spot_light);   /* C4R2: + the light sweep (only its rows cost more) */
            g_spot_on = 0;
        } else if (shadow) fb_copy(pixels, shadow);
        u64 t_copy1 = plat_time_us();
        int present_rc = plat_video_present(idx, frame_id);                    /* REV3.12r: the flip's return value is kept for the stall probe */
        u64 t_present1 = plat_time_us();
        frame_id++;
        amix_pump();   /* no-op unless main-thread fallback */
        artc_tick();   /* no-op unless the loader thread could not start */

        /* anim = ribbons/nebula/stars + fog field update; fog = fog draw;
         * panels = everything else between the anim layer and the copy */
        u64 panels_us = (t_panels1 - t_tiles1) + (t_tiles0 - t_anim1);
        panels_us = panels_us > g_fog_us ? panels_us - g_fog_us : 0;
        perf_frame(&perf, t_present1 - t_frame0, t_bg1 - t_bg0, t_anim1 - t_bg1, g_fog_us, t_tiles1 - t_tiles0,
                   panels_us, t_copy1 - t_panels1, t_present1 - t_copy1);
        lperf_frame(launch_phase, t_present1, t_copy1 - t_frame0, t_ms);     /* C4: launch phases 1-2 (no-op while browsing) */
        {
            u64 fr_us = t_present1 - t_frame0, pr_us = t_present1 - t_copy1, cpu_us = fr_us - pr_us;   /* REV3.12r: CPU render time and presentation wait, apart */
            int stall = (pr_us > 20000 && cpu_us <= ANIM_CPU_BUDGET_US);
            if (launch_phase >= 1) stall = 0;                                     /* C4: during a launch the LAUNCH PERF summary reports instead (no UDP lines mid-animation) */
            if (stall) {                                                            /* the frame was ready in time; the flip retired late -- recorded, not attributed */
                present_stall_run++;
                printf("PERF: PRESENT STALL %lu us: cpu %lu us (bg=%lu panels=%lu copy=%lu) | screen=%s nav_idle=%u prev_present=%lu flip_rc=%d fb=%d frame=%u consecutive=%u\n",
                       (unsigned long)pr_us, (unsigned long)cpu_us, (unsigned long)(t_bg1 - t_bg0), (unsigned long)panels_us, (unsigned long)(t_copy1 - t_panels1),
                       screen == SCR_PAGE ? "page" : "dash", (unsigned)(t_ms - last_nav_ms), (unsigned long)prev_present_us, present_rc, idx, (unsigned)frame_id, (unsigned)present_stall_run);
            } else present_stall_run = 0;
            if (fr_us > 25000 && launch_phase == 0) {                              /* REV3.12j: identify any hitch on the next run (C4: not during a launch) */
                printf("PERF: SLOW FRAME %lu us: bg=%lu anim=%lu fog=%lu tiles=%lu panels=%lu copy=%lu present=%lu | screen=%s trans=%d tr_dt=%u recent=%d flow_off=%d hero_fading=%d stale=%d baked=%d nav_idle=%u cause=%s cpu=%lu hshow=%d region=%s diag=%d\n",
                       (unsigned long)fr_us, (unsigned long)(t_bg1 - t_bg0), (unsigned long)(t_anim1 - t_bg1), (unsigned long)g_fog_us,
                       (unsigned long)(t_tiles1 - t_tiles0), (unsigned long)panels_us, (unsigned long)(t_copy1 - t_panels1), (unsigned long)pr_us,
                       screen == SCR_PAGE ? "page" : "dash", (int)trans, (unsigned)(trans != TR_NONE ? t_ms - trans_t0 : 0), g_recent_n, (int)flow_off_q8, hero_fading, hero_stale, g_page_baked, (unsigned)(t_ms - last_nav_ms),
                       cpu_us > 16000 ? "cpu" : stall ? "present" : "mixed", (unsigned long)cpu_us, hero_show ? (hero_show == hero_sc[0] ? 1 : 2) : 0,
                       screen == SCR_PAGE ? (ps.region == PG_MENU ? "menu" : ps.region == PG_ACTIONS ? "actions" : "flow") : (fs.region == REG_SUBMENU ? "submenu" : "picker"),
                       (int)(screen == SCR_PAGE && ps.diag_on));   /* REV3.13u2 */
            }
            prev_present_us = pr_us;
        }

        /* governor: if 45+ of the last 60 frames spent more than the CPU
         * budget, step the animation (and fog) tier down; never up. */
        if (perf.window_closed) {
            perf.window_closed = 0;
            if (g_dcov_misses || g_dcov_async_done || g_spine_bakes_total || g_dcov_prefetches || g_dcov_noslot || g_spine_remirror) {   /* REV3.12l: bake statistics */
                int pending = 0; for (int r = 0; r < DCOV_INFLIGHT; r++) if (g_dcov_req[r].state == 1 || g_dcov_req[r].state == 2) pending++;
                printf("PERF: bakes: dcov hit=%u miss=%u standin=%u (max %u/frame) prefetch=%u async_done=%u jobs=%u pending=%u noslot=%u | spine bakes=%u (near %u far %u, max %u/frame) remirror=%u capped=%u\n",
                       (unsigned)g_dcov_hits, (unsigned)g_dcov_misses, (unsigned)g_dcov_standins, (unsigned)g_dcov_standin_max, (unsigned)g_dcov_prefetches, (unsigned)g_dcov_async_done,
                       (unsigned)g_dcov_jobs_posted, pending, (unsigned)g_dcov_noslot, (unsigned)g_spine_bakes_total, (unsigned)g_spine_bakes_near, (unsigned)g_spine_bakes_far, (unsigned)g_spine_bake_max, (unsigned)g_spine_remirror, (unsigned)g_spine_capped);
                g_dcov_hits = g_dcov_misses = g_dcov_standins = g_dcov_standin_max = g_dcov_prefetches = g_dcov_async_done = g_dcov_jobs_posted = g_dcov_noslot = 0;
                g_spine_bakes_total = g_spine_bake_max = g_spine_capped = g_spine_bakes_near = g_spine_bakes_far = g_spine_remirror = 0;
            }
            if (g_hero_steps || g_hero_finals || g_hero_holds_busy || g_hero_holds_late) {   /* REV3.12r */
                printf("PERF: hero pipeline: steps=%u finals=%u holds: slot busy %u, step late %u\n", (unsigned)g_hero_steps, (unsigned)g_hero_finals, (unsigned)g_hero_holds_busy, (unsigned)g_hero_holds_late);
                g_hero_steps = g_hero_finals = g_hero_holds_busy = g_hero_holds_late = 0;
            }
            if (perf.last_over >= 45 && anim_tier > ANIM_TIER_MIN) {
                anim_tier--;
                printf("ANIM: tier -> %d (%u/60 frames over %u us CPU budget)\n", anim_tier, (unsigned)perf.last_over, (unsigned)ANIM_CPU_BUDGET_US);
            }
        }
    }

    {
        u64 total_us = plat_time_us() - perf.session_t0_us;
        u64 fps_x100 = total_us ? (perf.session_frames * 100000000ull / total_us) : 0;
        printf("PERF: session frames=%u total_ms=%lu fps_x100=%lu\n", (unsigned)perf.session_frames, (unsigned long)(total_us / 1000), (unsigned long)fps_x100);
        printf("ANIM: session ended at tier %d\n", anim_tier);
        printf("PERF: session present stalls (present wait > 20 ms with the CPU under budget): %u\n", (unsigned)perf.session_present_stalls);
    }

    int handoff_safe = 1;
    void *usleep_fn = do_launch ? SYM(G, D, LIBKERNEL_HANDLE, "sceKernelUsleep") : 0;
    int splash_held = do_launch && splash_fbs >= 2;      /* REV3.15g3a: both framebuffers hold the finished splash and buffer 0 is the one on screen */
    if (do_launch && !splash_held) { /* REV3.14g1 path (no splash could be made): one black frame on both buffers */
        plat_video_fill(0, 0xFF000000u); plat_video_fill(1, 0xFF000000u);
        plat_video_present(0, frame_id); frame_id++;
        plat_video_present(1, frame_id); frame_id++;
        printf("PLAY: handing off to %s -- display black, shutting the frontend down\n", g_consumers[page_ci].name);
    } else if (do_launch) {
        printf("PLAY: t+%u ms handing off to %s -- the splash is on screen; %u launch frames, slowest %lu us of CPU; audio fade %s\n",
               (unsigned)((plat_time_us() - t_start_us) / 1000 - launch_t0), g_consumers[page_ci].name, (unsigned)fx_frames, (unsigned long)fx_max_us,
               astop_posted == 1 ? "ran on the loader thread" : "ran on the render thread");
    }

    s64 flex_exit0 = lpf_avail(G, flexfn);     /* G5: before any teardown */
    printf("FLEX EXIT BEGIN: avail %ld B (%ld B since INIT DONE -- the session's own drift; %ld B since entry)\n",
           (long)flex_exit0, (long)lpf_delta(flex_exit0, flex_init_done), (long)lpf_delta(flex_exit0, flex_entry));

    int fe_loader_ok = 0, fe_mixer_ok = 0, fe_audio_ok = 1;   /* UI-03: Exit to PS5 Home needs all three */
    artc_stop();                     /* loader thread + pack fds, before the direct block goes away */
    if (!usleep_fn) usleep_fn = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelUsleep");
    {   /* REV3.14g1: this image's memory is reclaimed after the return, so the loader thread must really be gone.
           G5: on EVERY exit (launch or operator), wait for the function to return, then JOIN the thread so
           libkernel releases its stack and thread object instead of keeping an exited thread for the session. */
        for (int i = 0; i < 200 && !__atomic_load_n(&g_loader_exited, __ATOMIC_ACQUIRE); i++) if (usleep_fn) NC(G, usleep_fn, 5000, 0, 0, 0, 0, 0);
        int exited = __atomic_load_n(&g_loader_exited, __ATOMIC_ACQUIRE);
        if (do_launch) handoff_safe = exited;
        int jrc = loader_join(G, D);
        fe_loader_ok = exited && (jrc == 0 || jrc == -1);
        printf("PLAY: art loader thread %s; join -> %d (%s)\n",
               exited ? "has exited" : (do_launch ? "DID NOT EXIT within 1 s -- the launch is abandoned and the session must end" : "DID NOT EXIT within 1 s"),
               jrc, jrc == 0 ? "JOINED, stack released" : jrc == -1 ? "no thread to join" : jrc == -2 ? "NOT joined: still running" : jrc == -3 ? "scePthreadJoin unresolved" : "join FAILED");
    }
    /* V2: stop the mixer BEFORE the port is closed, so no grain is submitted
     * to a closing port and the host title gets its audio back cleanly. */
    {
        u64 t0 = plat_time_us();
        amix_stop(G, D);
        printf("AUDIO: mixer stopped in %lu us, grains mixed=%lu, submitted=%lu, errors=%lu\n",
               (unsigned long)(plat_time_us() - t0), (unsigned long)amix_grains(),
               (unsigned long)plat_audio_submitted(), (unsigned long)plat_audio_errors());
        /* G5: reclaim the mixer thread. amix_stop() waited for `done`; the join
           then completes as soon as the thread has left libkernel's exit path. */
        u64 t1 = plat_time_us();
        int jrc = amix_join(G, D);
        fe_mixer_ok = (jrc == 0 || jrc == AMIX_JOIN_NONE);
        printf("AUDIO: mixer thread join -> %d (%s) in %lu us\n", jrc,
               jrc == 0 ? "JOINED, stack released" : jrc == AMIX_JOIN_NONE ? "no thread to join" :
               jrc == AMIX_JOIN_RUNNING ? "NOT joined: the thread did not stop" : jrc == AMIX_JOIN_NOSYM ? "scePthreadJoin unresolved" : "join FAILED",
               (unsigned long)(plat_time_us() - t1));
        s64 v = lpf_avail(G, flexfn);
        printf("FLEX THREADS DOWN: avail %ld B (%ld B since EXIT BEGIN -- what stopping + joining both threads gave back)\n",
               (long)v, (long)lpf_delta(v, flex_exit0));
    }
    /* G4: the session port is CLOSED only on a real exit. On a launch hand-off it
       is flushed, detached and left open in the launch block for the consumer;
       on operator exit it is flushed and closed with the result logged, then the
       close probe answers whether closing frees a port in this process. */
    {
        s32 h_before = plat_audio_handle();
        if (do_launch && handoff_safe && g_lpl && h_before >= 0) {
            s32 h = plat_audio_detach();
            g_lpl->aud_magic = LPL_AUD_MAGIC; g_lpl->aud_handle = h;
            printf("AUDIO: session port %d stays open across the hand-off (flush rc 0x%08x); the consumer adopts it\n", (int)h, (unsigned)plat_audio_last_flush_rc());
        } else {
            plat_audio_shutdown();
            fe_audio_ok = (h_before < 0) || plat_audio_last_close_rc() == 0;
            if (g_lpl && h_before >= 0) {
                g_lpl->aud_closes++; g_lpl->aud_last_close_rc = plat_audio_last_close_rc();
                if (g_lpl->aud_last_close_rc == 0) g_lpl->aud_magic = 0;   /* a failed close leaves the record for the log's sake */
                printf("AUDIO LEDGER FINAL: opens %u, open failures %u, adoptions %u, closes %u, last close rc 0x%08x%s\n",
                       (unsigned)g_lpl->aud_opens, (unsigned)g_lpl->aud_open_fail, (unsigned)g_lpl->aud_adopts, (unsigned)g_lpl->aud_closes,
                       (unsigned)g_lpl->aud_last_close_rc, g_lpl->aud_opens == 1u && g_lpl->aud_open_fail == 0u ? " -- ONE port for the whole session" : " -- MORE THAN ONE OPEN THIS SESSION, see the lines above");
            }
#if GUIREV2_AUDIO_CLOSE_PROBE
            if (!do_launch && h_before >= 0) { int pv = plat_audio_close_probe(); printf("AUDIO PROBE: result %d (1 = close frees, 0 = close does not free, <0 = no probe)\n", pv); }
#endif
        }
    }
    if (do_launch && usleep_fn) NC(G, usleep_fn, 50000, 0, 0, 0, 0, 0);   /* REV3.14g1: grace for the mixer thread's last instructions (its module exposes no exit flag) */
    plat_pad_shutdown();
    if (splash_held && handoff_safe) {
        /* REV3.15g3a: leave the session display exactly as it is. plat_video_shutdown(ext, 1) would blank both
           framebuffers; the splash has to stay up through the handoff. Nothing else in that call is needed here:
           the session record was written into ext when the display was opened or reused, and the last present
           above already waited for and consumed its own flip event, so no event is handed to the next program. */
        printf("VIDEO: session display left on the launch splash (not blanked; record kept in ext)\n");
    } else {
        plat_video_shutdown(ext, (do_launch && handoff_safe) ? 1 : 0);    /* REV3.14g1: keep the session display for the consumer; finalize on a real exit */
    }
    if (g_lpl) { if (splash_held && handoff_safe) g_lpl->req_flags |= LPL_RQ_SPLASH_HELD; else g_lpl->req_flags &= ~LPL_RQ_SPLASH_HELD; }
    dmem_shutdown();                 /* packs + shadow + bgcache: unmap VA, release physical */
    {
        s64 st = do_launch ? (handoff_safe ? LPL_FE_LAUNCH : LPL_FE_STUCK) : LPL_FE_EXIT;
        if (!do_launch && g_exit_final_kind == EXK_HOME) {                     /* UI-03: never a blind kill -- only after a verified clean shutdown */
            if (fe_loader_ok && fe_mixer_ok && fe_audio_ok && g_killapp_ok && g_lpl) {
                st = LPL_FE_EXIT_HOME;
                printf("EXIT: clean shutdown verified (loader joined, mixer joined, audio port closed, direct memory released) -- the launch shell will call killApp once\n");
            } else {
                printf("EXIT: Exit to PS5 Home DOWNGRADED to a normal exit -- loader %s, mixer %s, audio close %s, killApp %s; the host application is NOT ended\n",
                       fe_loader_ok ? "ok" : "NOT joined", fe_mixer_ok ? "ok" : "NOT joined", fe_audio_ok ? "ok" : "FAILED", g_killapp_ok ? "available" : "unavailable");
            }
        }
        if (do_launch && !handoff_safe && g_lpl) g_lpl->action = LPL_ACT_NONE;
        s64 v = lpf_avail(G, flexfn);      /* G5: everything but the arena is down */
        printf("FLEX BEFORE ARENA UNMAP: avail %ld B (%ld B vs entry; the arena's %u B come back on the next line, so RETURN should read entry %ld B)\n",
               (long)v, (long)lpf_delta(v, flex_entry), (unsigned)GUIREV2_ARENA_SIZE, (long)flex_entry);
        printf("PLAY: frontend returning status %ld%s\n", (long)st, g_lpl ? " to the launch shell" : "");
        if (g_lpl && st != LPL_FE_STUCK) NC(G, munmap, (u64)arena, GUIREV2_ARENA_SIZE, 0, 0, 0, 0);   /* REV3.14g1: under the shell this image is entered repeatedly -- do not leak its 1 MiB arena per entry (nothing may touch the arena after this line) */
        /* G5: the only line after the arena is gone -- printf's buffers may live there, bmsg's do not (hex) */
        bmsg(G, sendto, log_fd, log_sa_copy, "FLEX RETURN (hex bytes, arena unmapped):", (u64)lpf_avail(G, flexfn));
        ext->status = st;
        ext->step = do_launch ? 98 : 99;
    }
}
