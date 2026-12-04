/* N64 R2/R3 (EXPERIMENTAL, Claude 2026-11-27) -- the thread primitives the renderer's worker pool (n64_par.c) and the
 * audio queue (n64_aq.c) need. Console: n64_thr.c (libkernel scePthread*, sceKernelReadTsc, through the runtime's
 * native-call gadget). PC harness: tools/n64_thr_host.c (POSIX threads), so the PC runs the same pool and queue code.
 * R3: worker stacks can come from the N64 heap (n64t_stack_alloc + n64t_thread_create_stack: the system thread library
 * then neither maps nor keeps a stack for them -- R2 Session G left 2 MiB of flexible memory behind), and the free
 * flexible memory can be read (n64t_flex_avail) for the log. GPL-2.0-or-later. */
#ifndef N64_THR_H
#define N64_THR_H
#include <stdint.h>

typedef struct { uint64_t h; } n64t_thread;
typedef struct { uint64_t h[8]; } n64t_mutex;        /* storage for a scePthreadMutex handle or a pthread_mutex_t */
typedef struct { uint64_t h[8]; } n64t_cond;         /* storage for a scePthreadCond handle or a pthread_cond_t */

#define N64T_STACK_BYTES (256u << 10)               /* one worker stack */

int      n64t_ready(void);                           /* 1 when threads can be created (console: symbols resolved) */
int      n64t_thread_create(n64t_thread *t, void *(*fn)(void *), void *arg, const char *name);   /* system stack */
/* stack/bytes from n64t_stack_alloc (NULL = the system's stack). 0 = started. The caller frees the stack only after a
 * successful join. */
int      n64t_thread_create_stack(n64t_thread *t, void *(*fn)(void *), void *arg, const char *name, void *stack, uint32_t bytes);
void    *n64t_stack_alloc(uint32_t *bytes);         /* N64T_STACK_BYTES from the N64 heap, 16 KiB aligned; NULL if none */
void     n64t_stack_free(void *p);
const char *n64t_stack_mode(void);                   /* how worker stacks are provided (for the log) */
int      n64t_thread_join(n64t_thread t);            /* 0 = joined */
int      n64t_mutex_init(n64t_mutex *m);
void     n64t_mutex_lock(n64t_mutex *m);
void     n64t_mutex_unlock(n64t_mutex *m);
void     n64t_mutex_destroy(n64t_mutex *m);
int      n64t_cond_init(n64t_cond *c);
void     n64t_cond_wait(n64t_cond *c, n64t_mutex *m);
void     n64t_cond_signal(n64t_cond *c);
void     n64t_cond_broadcast(n64t_cond *c);
void     n64t_cond_destroy(n64t_cond *c);
uint64_t n64t_ticks(void);                           /* a monotonic counter (console: TSC) */
uint64_t n64t_ticks_per_sec(void);
uint64_t n64t_flex_avail(void);                      /* free flexible memory in bytes (console); 0 = unknown */
int      n64t_set_priority(n64t_thread t, int prio); /* console scePthreadSetprio (lower = more urgent); 0 = set */
/* S1 SCHED BEGIN */
uint64_t n64t_self(void);                            /* the calling thread's handle (0 = unknown) */
int      n64t_get_affinity(uint64_t th, uint64_t *mask);   /* 0 = read */
int      n64t_set_affinity(uint64_t th, uint64_t mask);    /* 0 = set (console scePthreadSetaffinity) */
int      n64t_get_priority(uint64_t th, int *prio);        /* 0 = read */
int      n64t_set_priority_h(uint64_t th, int prio);       /* 0 = set */
void     n64t_sched_note(const char *who, uint64_t th);    /* one log line: the scheduler's view of the thread */
/* S1 SCHED END */

/* the renderer's worker pool (n64_par.c) */
#ifndef N64_AL_MAX_WORKERS
#define N64_AL_MAX_WORKERS 1u
#endif
struct n64p_stats {
    uint32_t lanes;                                  /* lanes in use, the calling thread included */
    uint32_t requested;                              /* lanes asked for by the renderer */
    uint32_t threads_failed;                         /* worker threads that did not start */
    uint32_t started;                                /* worker threads started (whole session) */
    uint32_t joined;                                 /* worker threads joined at shutdown */
    uint32_t pool_starts;                            /* times worker threads were created (R3: once per session) */
    uint32_t pool_reuses;                            /* renderer restarts that reused the running workers */
    uint32_t heap_stacks;                            /* workers running on N64-heap stacks */
    uint64_t runs;                                   /* parallel_run() calls (renderer batches) */
    uint64_t caller_wait;                            /* ticks the calling thread waited for workers after its own lane */
    uint64_t busy[N64_AL_MAX_WORKERS];               /* ticks each lane spent in renderer work */
    uint64_t sleeps;                                 /* worker waits that blocked (no new batch within the spin) */
/* S1 SCHED BEGIN */
    uint64_t start_lat[N64_AL_MAX_WORKERS];          /* ticks from a batch being posted to each worker lane starting it */
/* S1 SCHED END */
};
void n64p_get_stats(struct n64p_stats *s);
void n64p_shutdown(void);                            /* R3: stop and join the workers (main.c, after n64g_unload) */
/* M3 DEFAULT BEGIN */
struct n64p_sched_result {                           /* N64 M3: the scheduling outcome of the last pool start */
    uint32_t requested, effective;                   /* modes 0..3 (bit 0 pin, bit 1 priority) */
    int prio, pin;                                   /* 1 = held */
    int restored;                                    /* 1 = the main mask was given back and read back, -1 = not verified */
};
extern struct n64p_sched_result n64p_sched;
uint32_t n64p_sched_mode_from_request(uint32_t req_flags);
const char *n64p_sched_name(uint32_t mode);
/* M3 DEFAULT END */

#endif
