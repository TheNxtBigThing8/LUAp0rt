/* N64 CONSOLE (EXPERIMENTAL) -- per-game cartridge saves; see n64_saves.c. */
#ifndef N64_SAVES_H
#define N64_SAVES_H
#include <stddef.h>
void n64s_make_id(const unsigned char *rom, size_t n, char *out, size_t cap);
int  n64s_prepare(const char *id, unsigned char *block, size_t n);   /* restore the master if there is one */
int  n64s_settled(void);
int  n64s_persist(const char *why);                                 /* 1 written, 0 unchanged, -1 failed */
extern int n64s_persist_count, n64s_persist_fail;
#endif
