/* LUAp0rt V1_C5 (staged by tools/softrdp_patch.py) -- per-thread storage without TLS.
 * SR_TLS_SLOTS copies of each former _Thread_local variable; sr_tls_slot() says which copy the calling thread owns:
 * 0 for the emulation thread (every thread SoftRDP did not create), 1.. for the executor and the pool workers, each of
 * which runs on a heap stack registered by the LUAp0rt platform layer (softrdp_glue/sr_threads_luaport.c).
 * `const`: a thread's slot never changes while it runs, so the compiler may reuse one answer within a function.
 * GPL-2.0-or-later (LUAp0rt N64 integration). */
#ifndef SR_TLS_H
#define SR_TLS_H
#include <stdint.h>
#define SR_TLS_SLOTS 7u
/*<R2F*/#undef SR_TLS_SLOTS
#define SR_TLS_SLOTS 8u   /* LUAp0rt R2F: + render lane 3 (n64_r2f) */
/*R2F>*/uint32_t sr_tls_slot(void) __attribute__((const));
#endif
