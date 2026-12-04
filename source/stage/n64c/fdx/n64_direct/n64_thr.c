/* N64 R2/R3 (EXPERIMENTAL, Claude 2026-11-27) -- console thread primitives for the renderer's worker pool (n64_par.c)
 * and the audio queue (n64_aq.c). libkernel's scePthread* calls and the TSC, resolved by name the way runtime/platform.c
 * resolves scePthreadCancel and called through the host eboot's native-call gadget (core.h NC). Nothing here is reached
 * before n64t_init() succeeded; if a required symbol is missing, n64t_ready() stays 0: the renderer keeps one lane and
 * the audio goes straight to the port (R2 behaviour).
 * R3: worker stacks (256 KiB each) come from the N64 heap -- released with it at exit -- when libkernel lets a thread be
 * given its stack (scePthreadAttrSetstack, else scePthreadAttrSetstackaddr + Setstacksize); otherwise the system's.
 * R2 Session G left 2 MiB of flexible memory behind with system stacks and three pool restarts. The free flexible
 * memory is readable for the log (sceKernelAvailableFlexibleMemorySize). GPL-2.0-or-later. */
#include "core.h"
#include "n64_thr.h"
#include <stdio.h>

int  posix_memalign(void **p, unsigned long align, unsigned long n);   /* n64_heap.c (the N64 heap) */
void free(void *p);

#define N64T_STACK_ALIGN (16u << 10)

static void *TG;                                    /* the gadget: read-only once n64t_init() has run */
static void *f_create, *f_join, *f_ainit, *f_astack, *f_adestroy;
static void *f_minit, *f_mlock, *f_munlock, *f_mdestroy;
static void *f_cinit, *f_cwait, *f_csignal, *f_cbcast, *f_cdestroy;
static void *f_tsc, *f_tscf;
static void *f_asetstack, *f_asetaddr;              /* R3: optional, a caller-provided stack */
static void *f_flex;                                /* R3: optional, sceKernelAvailableFlexibleMemorySize */
static void *f_self, *f_getaff, *f_getprio;         /* optional: only for the one-time scheduling record */
static void *f_setprio;                             /* R3: optional, scePthreadSetprio (the audio worker) */
/* S1 SCHED BEGIN */
static void *f_setaff;                              /* S1: optional, scePthreadSetaffinity */
/* S1 SCHED END */
static int ready;
static uint64_t tsc_hz;

/* one log line per thread: the scheduler's view of it (diagnosis only; nothing depends on the values) */
static void sched_note(const char *who, u64 th)
{
    u64 mask = 0; s32 prio = -1, ra = -1, rp = -1;
    if (!f_getaff || !f_getprio || !th) return;
    ra = (s32)NC(TG, f_getaff, th, (u64)&mask, 0, 0, 0, 0);
    rp = (s32)NC(TG, f_getprio, th, (u64)&prio, 0, 0, 0, 0);
    printf("N64 THREADS: %s priority %d (rc 0x%x), CPU affinity 0x%llx (rc 0x%x)\n", who, (int)prio, (unsigned)rp,
           (unsigned long long)mask, (unsigned)ra);
}

int n64t_init(void *G, void *D)
{
    static const char *names[] = { "scePthreadCreate", "scePthreadJoin", "scePthreadAttrInit", "scePthreadAttrSetstacksize",
        "scePthreadAttrDestroy", "scePthreadMutexInit", "scePthreadMutexLock", "scePthreadMutexUnlock", "scePthreadMutexDestroy",
        "scePthreadCondInit", "scePthreadCondWait", "scePthreadCondSignal", "scePthreadCondBroadcast", "scePthreadCondDestroy",
        "sceKernelReadTsc", "sceKernelGetTscFrequency" };
    void **slots[] = { &f_create, &f_join, &f_ainit, &f_astack, &f_adestroy, &f_minit, &f_mlock, &f_munlock, &f_mdestroy,
        &f_cinit, &f_cwait, &f_csignal, &f_cbcast, &f_cdestroy, &f_tsc, &f_tscf };
    unsigned i, missing = 0;
    TG = G;
    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        *slots[i] = SYM(G, D, LIBKERNEL_HANDLE, names[i]);
        if (!*slots[i]) { printf("N64 THREADS: %s unresolved\n", names[i]); if (i < 14u) missing++; }
    }
    /* the TSC only feeds the timing record: without it the threads still run and the record reads 0 */
    if (f_tsc && f_tscf) {
        tsc_hz = NC(TG, f_tscf, 0, 0, 0, 0, 0, 0);
        if (tsc_hz < 1000000u) { printf("N64 THREADS: TSC frequency %llu Hz is not usable; no timing record\n", (unsigned long long)tsc_hz); tsc_hz = 0; }
    }
    if (!tsc_hz) f_tsc = 0;
    f_asetstack = SYM(G, D, LIBKERNEL_HANDLE, "scePthreadAttrSetstack");
    if (!f_asetstack) f_asetaddr = SYM(G, D, LIBKERNEL_HANDLE, "scePthreadAttrSetstackaddr");
    f_flex = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelAvailableFlexibleMemorySize");
    f_self = SYM(G, D, LIBKERNEL_HANDLE, "scePthreadSelf");
    f_getaff = SYM(G, D, LIBKERNEL_HANDLE, "scePthreadGetaffinity");
    f_getprio = SYM(G, D, LIBKERNEL_HANDLE, "scePthreadGetprio");
    f_setprio = SYM(G, D, LIBKERNEL_HANDLE, "scePthreadSetprio");
/* S1 SCHED BEGIN */
    f_setaff = SYM(G, D, LIBKERNEL_HANDLE, "scePthreadSetaffinity");
/* S1 SCHED END */
    if (f_self) sched_note("main thread", NC(TG, f_self, 0, 0, 0, 0, 0, 0));
    ready = missing ? 0 : 1;
    return ready ? 0 : -1;
}

int n64t_ready(void) { return ready; }

const char *n64t_stack_mode(void)
{
    return f_asetstack ? "N64 heap (scePthreadAttrSetstack)" : f_asetaddr ? "N64 heap (scePthreadAttrSetstackaddr)" : "system";
}

void *n64t_stack_alloc(uint32_t *bytes)
{
    void *p = 0;
    *bytes = 0;
    if (!f_asetstack && !f_asetaddr) return 0;       /* no way to hand the stack over: the system provides one */
    if (posix_memalign(&p, N64T_STACK_ALIGN, N64T_STACK_BYTES) != 0) return 0;
    *bytes = N64T_STACK_BYTES;
    return p;
}

void n64t_stack_free(void *p) { if (p) free(p); }

int n64t_thread_create_stack(n64t_thread *t, void *(*fn)(void *), void *arg, const char *name, void *stack, uint32_t bytes)
{
    u64 attr = 0, th = 0;
    s32 r, rs = 0;
    if (!ready) return -1;
    if ((s32)NC(TG, f_ainit, (u64)&attr, 0, 0, 0, 0, 0) != 0) return -1;
    if (stack && bytes) {
        if (f_asetstack) rs = (s32)NC(TG, f_asetstack, (u64)&attr, (u64)stack, (u64)bytes, 0, 0, 0);
        else {
            rs = (s32)NC(TG, f_asetaddr, (u64)&attr, (u64)stack, 0, 0, 0, 0);
            if (rs == 0) rs = (s32)NC(TG, f_astack, (u64)&attr, (u64)bytes, 0, 0, 0, 0);
        }
        if (rs != 0) {                                /* refused: fail rather than run on a stack we did not give */
            printf("N64 THREADS: set stack for %s -> 0x%08x; thread not started\n", name, (unsigned)rs);
            (void)NC(TG, f_adestroy, (u64)&attr, 0, 0, 0, 0, 0);
            return -1;
        }
    } else (void)NC(TG, f_astack, (u64)&attr, N64T_STACK_BYTES, 0, 0, 0, 0);
    r = (s32)NC(TG, f_create, (u64)&th, (u64)&attr, (u64)fn, (u64)arg, (u64)name, 0);
    (void)NC(TG, f_adestroy, (u64)&attr, 0, 0, 0, 0, 0);
    if (r != 0) { printf("N64 THREADS: scePthreadCreate -> 0x%08x\n", (unsigned)r); return -1; }
    t->h = th;
    sched_note(name, th);
    return 0;
}

int n64t_thread_create(n64t_thread *t, void *(*fn)(void *), void *arg, const char *name)
{
    return n64t_thread_create_stack(t, fn, arg, name, 0, 0);
}

int n64t_thread_join(n64t_thread t)
{
    u64 rv = 0;
    return (s32)NC(TG, f_join, t.h, (u64)&rv, 0, 0, 0, 0) == 0 ? 0 : -1;
}

int  n64t_mutex_init(n64t_mutex *m) { m->h[0] = 0; return (s32)NC(TG, f_minit, (u64)&m->h[0], 0, (u64)"n64_sync", 0, 0, 0) == 0 ? 0 : -1; }
void n64t_mutex_lock(n64t_mutex *m) { (void)NC(TG, f_mlock, (u64)&m->h[0], 0, 0, 0, 0, 0); }
void n64t_mutex_unlock(n64t_mutex *m) { (void)NC(TG, f_munlock, (u64)&m->h[0], 0, 0, 0, 0, 0); }
void n64t_mutex_destroy(n64t_mutex *m) { (void)NC(TG, f_mdestroy, (u64)&m->h[0], 0, 0, 0, 0, 0); }
int  n64t_cond_init(n64t_cond *c) { c->h[0] = 0; return (s32)NC(TG, f_cinit, (u64)&c->h[0], 0, (u64)"n64_sync", 0, 0, 0) == 0 ? 0 : -1; }
void n64t_cond_wait(n64t_cond *c, n64t_mutex *m) { (void)NC(TG, f_cwait, (u64)&c->h[0], (u64)&m->h[0], 0, 0, 0, 0); }
void n64t_cond_signal(n64t_cond *c) { (void)NC(TG, f_csignal, (u64)&c->h[0], 0, 0, 0, 0, 0); }
void n64t_cond_broadcast(n64t_cond *c) { (void)NC(TG, f_cbcast, (u64)&c->h[0], 0, 0, 0, 0, 0); }
void n64t_cond_destroy(n64t_cond *c) { (void)NC(TG, f_cdestroy, (u64)&c->h[0], 0, 0, 0, 0, 0); }

/* S1 SCHED BEGIN */
uint64_t n64t_self(void) { return f_self ? NC(TG, f_self, 0, 0, 0, 0, 0, 0) : 0u; }
int n64t_get_affinity(uint64_t th, uint64_t *mask) { *mask = 0; return (f_getaff && th) ? (s32)NC(TG, f_getaff, th, (u64)mask, 0, 0, 0, 0) : -1; }
int n64t_set_affinity(uint64_t th, uint64_t mask) { return (f_setaff && th) ? (s32)NC(TG, f_setaff, th, mask, 0, 0, 0, 0) : -1; }
int n64t_get_priority(uint64_t th, int *prio) { s32 p = -1; int r = (f_getprio && th) ? (s32)NC(TG, f_getprio, th, (u64)&p, 0, 0, 0, 0) : -1; *prio = (int)p; return r; }
int n64t_set_priority_h(uint64_t th, int prio) { return (f_setprio && th) ? (s32)NC(TG, f_setprio, th, (u64)(s64)prio, 0, 0, 0, 0) : -1; }
void n64t_sched_note(const char *who, uint64_t th) { sched_note(who, th); }
/* S1 SCHED END */
uint64_t n64t_ticks(void) { return f_tsc ? NC(TG, f_tsc, 0, 0, 0, 0, 0, 0) : 0u; }
uint64_t n64t_ticks_per_sec(void) { return tsc_hz; }

uint64_t n64t_flex_avail(void)
{
    u64 n = 0;
    if (!f_flex) return 0;
    return (s32)NC(TG, f_flex, (u64)&n, 0, 0, 0, 0, 0) == 0 ? n : 0;
}

int n64t_set_priority(n64t_thread t, int prio)
{
    s32 r;
    if (!f_setprio || !t.h) return -1;
    r = (s32)NC(TG, f_setprio, t.h, (u64)(s64)prio, 0, 0, 0, 0);
    sched_note(r == 0 ? "audio worker (priority set)" : "audio worker (priority NOT set)", t.h);
    return r == 0 ? 0 : -1;
}
