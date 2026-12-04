/* LUAp0rt SNES DIRECT (S1) -- the save-safety decision, kept apart so it can be tested on the PC.
 *
 * The pinned SNES consumer starts a game even when an EXISTING battery save cannot be used (size mismatch,
 * short read, core refusal): the game then runs on empty battery RAM and its first save overwrites the old
 * file. With no save service it runs without restoring or saving anything. In the direct-launch build the
 * frontend starts the game, so neither may happen silently: a battery-backed game is started only when its
 * save either restored or does not exist yet, through a working save service. A game without battery RAM
 * is always started. A refused game never reaches a commit, so the file on /savedata0 is left exactly as it
 * is; the reason is logged, shown, and returned to the frontend (res_session = SNES_SAVE_HELD). */
#ifndef LUAPORT_SNES_DIRECT_POLICY_H
#define LUAPORT_SNES_DIRECT_POLICY_H

#define SNES_SAVE_HELD  -725   /* session-local: the game was not started because its save could not be used */

/* 1 = the game may start. ram_size: the cartridge's battery size (0 = no battery). save_up: the save service
   is ready. restore_rc: snes_save_restore()'s result (SNES_SAVE_OK 0, SNES_SAVE_NOFILE 2 allowed; negative
   = a file exists that could not be used). */
static inline int snes_direct_save_ok(unsigned ram_size, int save_up, int restore_rc)
{
    if (!ram_size) return 1;
    if (!save_up) return 0;
    return restore_rc >= 0;
}

#endif
