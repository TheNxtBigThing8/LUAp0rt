/* N64 CONSOLE (EXPERIMENTAL) -- direct-memory heap for the N64 core; see n64_dmem.c. */
#ifndef N64_DMEM_H
#define N64_DMEM_H
int   n64_dmem_init(void *G, void *D, u64 bytes);   /* 1 on success; never logs (runs before shim_init) */
void *n64_dmem_base(void);
u64   n64_dmem_size(void);
u64   n64_dmem_phys(void);
u64   n64_dmem_total(void);
s32   n64_dmem_rc(void);
int   n64_dmem_shutdown(s32 *mr, s32 *rr);
#endif
