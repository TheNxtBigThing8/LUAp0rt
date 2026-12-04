/* SPACE_R2 (code-space recovery, 2026-11-23). A production build with SPACE_R2=1 (Makefile) defines GUIREV2_SPACE_R2=1:
 * every function marked LP_R2_STRIP goes to the section .luaport_r2_strip, which the Makefile removes from the object
 * before the link, so every other function in the object is generated exactly as before. Marked functions are never
 * referenced by live code or data in the production image (proved on the linked MF1R1 image by tools/space_r2_refs.py,
 * fixed point over every stored pointer and every code reference); the hosted harnesses keep all of them.
 * Without SPACE_R2 (every earlier build, every hosted harness) LP_R2_STRIP is empty: nothing changes. */
#ifndef LUAPORT_SPACE_R2_H
#define LUAPORT_SPACE_R2_H
#ifndef GUIREV2_SPACE_R2
#define GUIREV2_SPACE_R2 0
#endif
#if GUIREV2_SPACE_R2
#define LP_R2_STRIP __attribute__((section(".luaport_r2_strip")))
#else
#define LP_R2_STRIP
#endif
#endif
