/* LUAp0rt frontend -- Nintendo 64 consumer card: the visual values of its g_consumers[] row (Fable, 2026-11-28).
 *
 * The row itself (index 3, code "N64", art asset, `available`, capabilities) is the backend's; these are the fields the
 * handoff marks as visual. The backend row can use them directly:
 *
 *   { FE_N64_NAME, FE_N64_SUB, "N64", FE_N64_ART, FE_N64_TAGLINE, FE_N64_ACCENT, <available>, <caps>,
 *     FE_N64_FRONT_W, FE_N64_FRONT_H, FE_N64_THICK },
 *
 * - name / sub follow the other rows: the short name is the tile's big line, the full name sits under it and heads
 *   the system page ("GBA" / "Game Boy Advance", "SNES" / "Super Nintendo").
 * - the accent is a warm coral: every other accent is blue, violet or orange, so the card is recognisable at a glance
 *   without leaving the palette's saturation range. It drives the tile's inner glow, the page's rule and pills, the
 *   floor fog tint and the cover-flow fallback colour.
 * - the case shape is the landscape cardboard box (the SNES proportions): systems.json's n64 box art is 380 x 270.
 * No code: constants only. SPDX: original work. */
#ifndef FE_N64_CARD_H
#define FE_N64_CARD_H

#define FE_N64_NAME     "N64"
#define FE_N64_SUB      "Nintendo 64"
#define FE_N64_ART      "art_n64"
#define FE_N64_TAGLINE  "64-BIT WORLDS IN THREE DIMENSIONS"
#define FE_N64_ACCENT   0xFFFF6B5Cu
#define FE_N64_FRONT_W  380
#define FE_N64_FRONT_H  270
#define FE_N64_THICK    40

#endif
