/* N64 CONSOLE (EXPERIMENTAL, Claude 2026-11-27; R1: posix_memalign moved to n64_heap.c, which now also provides the
 * malloc family for this image) -- the C library calls the N64 core links that neither the LUAp0rt
 * runtime shim (runtime/shim.c: malloc family, stdio over sceKernel*, string, printf family, time, localtime) nor
 * LuaPSX's shimext.c (ctype tables, errno, strtoul, sscanf, strcasecmp, strdup, setvbuf, ...) provides.
 * The core is compiled against the glibc headers with fortify off and C17, as LuaPSX does for PCSX-ReARMed; this file
 * implements the glibc entry points those headers name. The list is exactly the build's undefined set
 * (tools/build_n64.sh prints it and fails on any symbol still missing).
 *   math       SSE4.1 rounding (roundsd/roundss) and sqrtsd: exact; fesetround programs MXCSR and the x87 control word
 *              (the cached interpreter's FPU emulation sets N64 rounding modes through it)
 *   threads    single-threaded semantics: angrylion runs synchronous (no worker pool) and nothing else starts a thread.
 *              pthread_create fails (EAGAIN) so any caller falls back; mutexes are no-ops
 *   files      the ROM arrives in memory and saves go through the memory API (n64_saves.c), so the POSIX file and
 *              directory calls are not used; they fail (-1, ENOSYS) and say so once each in the log
 *   time       clock_gettime from the runtime clock main.c registers (plat_time_us)
 *   misc       getenv -> NULL (every developer hook in the core stays off), setlocale -> "C", qsort, rand, strtol, ...
 * GPL-2.0-or-later. */
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>

int printf(const char *fmt, ...);
int *__errno_location(void);
unsigned long strtoul(const char *s, char **end, int base);
int sscanf(const char *s, const char *fmt, ...);
void *malloc(size_t n);
#define N64L_ENOSYS 38
#define N64L_EAGAIN 11
#define N64L_ESRCH  3

/* ------------------------------------------------------------------ one-time notes for calls that should not happen */
static unsigned n64l_noted[64];
static int n64l_fail(int slot, const char *what)
{
    if (slot >= 0 && slot < 64 && !n64l_noted[slot]) { n64l_noted[slot] = 1; printf("N64 LIBC: %s() is not provided on the console -- returned -1\n", what); }
    *__errno_location() = N64L_ENOSYS;
    return -1;
}
#define FAIL(slot, name) n64l_fail(slot, name)

/* ------------------------------------------------------------------------------------------------------- clock */
static unsigned long long (*n64l_us)(void);
void n64_libc_set_clock(unsigned long long (*us)(void)) { n64l_us = us; }
struct n64l_timespec { long tv_sec; long tv_nsec; };
int clock_gettime(int clk, struct n64l_timespec *ts)
{
    unsigned long long u = n64l_us ? n64l_us() : 0;
    (void)clk;
    if (!ts) return -1;
    ts->tv_sec = (long)(u / 1000000ull); ts->tv_nsec = (long)((u % 1000000ull) * 1000ull);
    return 0;
}
int clock_nanosleep(int clk, int flags, const struct n64l_timespec *rq, struct n64l_timespec *rem) { (void)clk; (void)flags; (void)rq; (void)rem; return 0; }
size_t strftime(char *s, size_t max, const char *fmt, const void *tm) { (void)fmt; (void)tm; if (max) s[0] = 0; return 0; }

/* -------------------------------------------------------------------------------------------------------- math */
typedef double __v2df __attribute__((vector_size(16)));      /* the SSE4.1 builtins' operand types (no intrinsics header) */
typedef float  __v4sf __attribute__((vector_size(16)));
double floor(double x)  { return __builtin_ia32_roundsd((__v2df){ 0, 0 }, (__v2df){ x, 0 }, 0x9)[0]; }
double ceil(double x)   { return __builtin_ia32_roundsd((__v2df){ 0, 0 }, (__v2df){ x, 0 }, 0xA)[0]; }
double trunc(double x)  { return __builtin_ia32_roundsd((__v2df){ 0, 0 }, (__v2df){ x, 0 }, 0xB)[0]; }
float  floorf(float x)  { return __builtin_ia32_roundss((__v4sf){ 0, 0, 0, 0 }, (__v4sf){ x, 0, 0, 0 }, 0x9)[0]; }
float  ceilf(float x)   { return __builtin_ia32_roundss((__v4sf){ 0, 0, 0, 0 }, (__v4sf){ x, 0, 0, 0 }, 0xA)[0]; }
float  truncf(float x)  { return __builtin_ia32_roundss((__v4sf){ 0, 0, 0, 0 }, (__v4sf){ x, 0, 0, 0 }, 0xB)[0]; }
double round(double x)  { double t = trunc(x); return (x - t >= 0.5) ? t + 1.0 : (t - x >= 0.5) ? t - 1.0 : t; }   /* halfway away from zero */
float  roundf(float x)  { float t = truncf(x); return (x - t >= 0.5f) ? t + 1.0f : (t - x >= 0.5f) ? t - 1.0f : t; }
double sqrt(double x)   { return __builtin_ia32_sqrtsd((__v2df){ x, 0 })[0]; }
float  sqrtf(float x)   { return __builtin_ia32_sqrtss((__v4sf){ x, 0, 0, 0 })[0]; }
/* glibc FE_TONEAREST 0, FE_DOWNWARD 0x400, FE_UPWARD 0x800, FE_TOWARDZERO 0xC00 (x87 RC bits); MXCSR RC is bits 13-14 */
int fesetround(int mode)
{
    unsigned int mx; unsigned short cw;
    if (mode & ~0xC00) return 1;
    __asm__ volatile ("stmxcsr %0" : "=m"(mx));
    mx = (mx & ~0x6000u) | ((unsigned)mode << 3);
    __asm__ volatile ("ldmxcsr %0" : : "m"(mx));
    __asm__ volatile ("fnstcw %0" : "=m"(cw));
    cw = (unsigned short)((cw & ~0xC00u) | (unsigned)mode);
    __asm__ volatile ("fldcw %0" : : "m"(cw));
    return 0;
}

/* -------------------------------------------------------------------------------------------- strings, numbers */
void *memchr(const void *s, int c, size_t n) { const unsigned char *p = s; for (; n; n--, p++) if (*p == (unsigned char)c) return (void *)p; return 0; }
size_t strspn(const char *s, const char *a)
{ size_t n = 0; for (; s[n]; n++) { const char *q = a; while (*q && *q != s[n]) q++; if (!*q) break; } return n; }
char *strpbrk(const char *s, const char *a) { for (; *s; s++) for (const char *q = a; *q; q++) if (*q == *s) return (char *)s; return 0; }
long strtol(const char *s, char **end, int base)
{
    const char *p = s; int neg = 0; unsigned long v;
    while (*p == ' ' || (*p >= '\t' && *p <= '\r')) p++;
    if (*p == '-' || *p == '+') neg = (*p++ == '-');
    v = strtoul(p, end, base);
    if (end && *end == p) *end = (char *)s;
    return neg ? -(long)v : (long)v;
}
long atol(const char *s) { return strtol(s, 0, 10); }
unsigned long __isoc23_strtoul(const char *s, char **e, int b) { return strtoul(s, e, b); }
double atof(const char *s)
{
    double v = 0.0, f = 0.1; int neg = 0, ex = 0, eneg = 0;
    while (*s == ' ' || (*s >= '\t' && *s <= '\r')) s++;
    if (*s == '-' || *s == '+') neg = (*s++ == '-');
    while (*s >= '0' && *s <= '9') v = v * 10.0 + (*s++ - '0');
    if (*s == '.') { s++; while (*s >= '0' && *s <= '9') { v += (*s++ - '0') * f; f *= 0.1; } }
    if (*s == 'e' || *s == 'E') {
        s++; if (*s == '-' || *s == '+') eneg = (*s++ == '-');
        while (*s >= '0' && *s <= '9') ex = ex * 10 + (*s++ - '0');
        while (ex-- > 0) v = eneg ? v / 10.0 : v * 10.0;
    }
    return neg ? -v : v;
}
int __isoc99_sscanf(const char *s, const char *fmt, ...)
{   /* the core's sscanf calls take at most 8 conversions; forward them to shimext's sscanf */
    va_list ap; void *a[8];
    va_start(ap, fmt); for (int i = 0; i < 8; i++) a[i] = va_arg(ap, void *); va_end(ap);
    return sscanf(s, fmt, a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]);
}
int __isoc99_fscanf(void *f, const char *fmt, ...) { (void)f; (void)fmt; return -1; }
int __isoc23_fscanf(void *f, const char *fmt, ...) { (void)f; (void)fmt; return -1; }
static int n64l_lower_tab[384];
static const int *n64l_lower_ptr;
const int **__ctype_tolower_loc(void)
{
    if (!n64l_lower_ptr) {
        for (int i = 0; i < 384; i++) { int c = i - 128; n64l_lower_tab[i] = (c >= 'A' && c <= 'Z') ? c + 32 : c; }
        n64l_lower_ptr = n64l_lower_tab + 128;
    }
    return &n64l_lower_ptr;
}
void qsort(void *base, size_t n, size_t sz, int (*cmp)(const void *, const void *))
{   /* insertion sort through a byte swap: the core sorts short lists (cheat codes, database indices) */
    unsigned char *b = base;
    for (size_t i = 1; i < n; i++)
        for (size_t j = i; j > 0 && cmp(b + (j - 1) * sz, b + j * sz) > 0; j--)
            for (size_t k = 0; k < sz; k++) { unsigned char t = b[(j - 1) * sz + k]; b[(j - 1) * sz + k] = b[j * sz + k]; b[j * sz + k] = t; }
}
static unsigned long n64l_seed = 1;
void srand(unsigned s) { n64l_seed = s; }
int rand(void) { n64l_seed = n64l_seed * 1103515245ul + 12345ul; return (int)((n64l_seed >> 16) & 0x7FFF); }
/* R1: posix_memalign moved to n64_heap.c (an aligned block of the R1 heap, so free() can take it back) */

/* ------------------------------------------------------------------------------------------------- environment */
char *getenv(const char *n) { (void)n; return 0; }
char *setlocale(int c, const char *l) { (void)c; (void)l; return (char *)"C"; }
long sysconf(int n) { (void)n; return 1; }
int getpriority(int w, unsigned who) { (void)w; (void)who; return 0; }
int setpriority(int w, unsigned who, int p) { (void)w; (void)who; (void)p; return 0; }
int prctl(int op, ...) { (void)op; return 0; }
int getrlimit(int r, void *l) { (void)r; (void)l; return FAIL(0, "getrlimit"); }
long syscall(long n, ...) { (void)n; return FAIL(1, "syscall"); }
int ferror(void *f) { (void)f; return 0; }

/* ---------------------------------------------------------------------------------------- threads (single-threaded) */
int pthread_create(void *t, const void *a, void *(*fn)(void *), void *arg) { (void)t; (void)a; (void)fn; (void)arg; printf("N64 LIBC: pthread_create refused (single-threaded build)\n"); return N64L_EAGAIN; }
int pthread_join(unsigned long t, void **r) { (void)t; (void)r; return N64L_ESRCH; }
int pthread_detach(unsigned long t) { (void)t; return N64L_ESRCH; }
int pthread_cancel(unsigned long t) { (void)t; return N64L_ESRCH; }
unsigned long pthread_self(void) { return 1; }
int pthread_equal(unsigned long a, unsigned long b) { return a == b; }
int pthread_setcancelstate(int s, int *o) { (void)s; if (o) *o = 0; return 0; }
int pthread_attr_init(void *a) { (void)a; return 0; }
int pthread_attr_destroy(void *a) { (void)a; return 0; }
int pthread_attr_setstacksize(void *a, size_t n) { (void)a; (void)n; return 0; }
int pthread_attr_setschedpolicy(void *a, int p) { (void)a; (void)p; return 0; }
int pthread_attr_setschedparam(void *a, const void *p) { (void)a; (void)p; return 0; }
int pthread_setschedparam(unsigned long t, int p, const void *s) { (void)t; (void)p; (void)s; return 0; }
int pthread_setaffinity_np(unsigned long t, size_t n, const void *s) { (void)t; (void)n; (void)s; return 0; }
int pthread_mutex_init(void *m, const void *a) { (void)m; (void)a; return 0; }
int pthread_mutex_destroy(void *m) { (void)m; return 0; }
int pthread_mutex_lock(void *m) { (void)m; return 0; }
int pthread_mutex_trylock(void *m) { (void)m; return 0; }
int pthread_mutex_unlock(void *m) { (void)m; return 0; }
int sched_yield(void) { return 0; }
int sched_get_priority_max(int p) { (void)p; return 0; }
int sched_get_priority_min(int p) { (void)p; return 0; }
int sched_setaffinity(int pid, size_t n, const void *s) { (void)pid; (void)n; (void)s; return 0; }

/* ------------------------------------------------------------- POSIX files and directories (not used: fail, note once) */
int open(const char *p, int fl, ...) { (void)p; (void)fl; return FAIL(10, "open"); }
long read(int fd, void *b, size_t n) { (void)fd; (void)b; (void)n; return FAIL(11, "read"); }
long write(int fd, const void *b, size_t n) { (void)fd; (void)b; (void)n; return FAIL(12, "write"); }
long pread(int fd, void *b, size_t n, long o) { (void)fd; (void)b; (void)n; (void)o; return FAIL(13, "pread"); }
long pwrite(int fd, const void *b, size_t n, long o) { (void)fd; (void)b; (void)n; (void)o; return FAIL(14, "pwrite"); }
long lseek(int fd, long o, int w) { (void)fd; (void)o; (void)w; return FAIL(15, "lseek"); }
int close(int fd) { (void)fd; return FAIL(16, "close"); }
int ftruncate(int fd, long n) { (void)fd; (void)n; return FAIL(17, "ftruncate"); }
int posix_fallocate(int fd, long o, long n) { (void)fd; (void)o; (void)n; return N64L_ENOSYS; }
int posix_fadvise(int fd, long o, long n, int a) { (void)fd; (void)o; (void)n; (void)a; return 0; }
int ioctl(int fd, unsigned long r, ...) { (void)fd; (void)r; return FAIL(18, "ioctl"); }
int fstatat(int d, const char *p, void *st, int f) { (void)d; (void)p; (void)st; (void)f; return FAIL(19, "fstatat"); }
int statfs(const char *p, void *b) { (void)p; (void)b; return FAIL(20, "statfs"); }
int fstatfs(int fd, void *b) { (void)fd; (void)b; return FAIL(21, "fstatfs"); }
int statvfs(const char *p, void *b) { (void)p; (void)b; return FAIL(22, "statvfs"); }
int fstatvfs(int fd, void *b) { (void)fd; (void)b; return FAIL(23, "fstatvfs"); }
int mkdir(const char *p, unsigned m) { (void)p; (void)m; return FAIL(24, "mkdir"); }
int rmdir(const char *p) { (void)p; return FAIL(25, "rmdir"); }
int remove(const char *p) { (void)p; return FAIL(26, "remove"); }
int rename(const char *a, const char *b) { (void)a; (void)b; return FAIL(27, "rename"); }
int chmod(const char *p, unsigned m) { (void)p; (void)m; return FAIL(28, "chmod"); }
int utimes(const char *p, const void *t) { (void)p; (void)t; return FAIL(29, "utimes"); }
void *opendir(const char *p) { (void)p; FAIL(30, "opendir"); return 0; }
void *readdir(void *d) { (void)d; return 0; }
int closedir(void *d) { (void)d; return 0; }
int dirfd(void *d) { (void)d; return FAIL(31, "dirfd"); }
