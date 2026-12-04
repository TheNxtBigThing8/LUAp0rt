/* libc functions PCSX-ReARMed needs that the LuaGB/LuaMD shim never did.
 *
 * The list is not guesswork: the core was linked and the undefined symbols
 * enumerated, then implemented here. Anything genuinely unreachable on our
 * path (compressed disc images, the dynarec) is stubbed to fail loudly rather
 * than silently returning something plausible.
 */

#include "core.h"
#include "shim.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

/* ---------------------------------------------------------- ctype ------- */

/* glibc resolves the <ctype.h> macros through these table lookups, so the
 * TABLE is the implementation -- isalnum(c) is (*__ctype_b_loc())[c] & _ISalnum
 * and nothing else.
 *
 * These were previously declared `= { 0 }` with a comment claiming an ASCII
 * table was "exact for our inputs". They were never filled in, so every
 * classification returned false and toupper() returned NUL. The host harness
 * could not see it because it links glibc's real tables; the console did:
 * CheckCdrom builds CdromId by filtering the boot EXE name through isalnum(),
 * got an empty string, and fell back to the placeholder SLUS99999 instead of
 * scus94183. That silently disables every CdromId-keyed lookup -- the
 * per-game hacks in Apply_Hacks_Cdrom, the cycle_multiplier overrides and the
 * memory-card naming.
 *
 * The bit values are glibc's, from its enum in <ctype.h>:
 *     _ISbit(n) = n < 8 ? (1 << n) << 8 : (1 << n) >> 8
 * The table is indexed from -128, hence the +128 bias on the pointer.
 *
 * Built at runtime rather than written out as a literal: the rules ARE the
 * definition, so generating from them cannot disagree with itself the way a
 * hand-typed 256-entry table can. tools/ctypetest.c diffs the result against
 * glibc entry by entry.
 */
#define C_UPPER  0x0100
#define C_LOWER  0x0200
#define C_ALPHA  0x0400
#define C_DIGIT  0x0800
#define C_XDIGIT 0x1000
#define C_SPACE  0x2000
#define C_PRINT  0x4000
#define C_GRAPH  0x8000
#define C_BLANK  0x0001
#define C_CNTRL  0x0002
#define C_PUNCT  0x0004
#define C_ALNUM  0x0008

/* Writable: .data is mapped RW by _start, separately from the RX code alias. */
static unsigned short ctype_table[384];
static int upper_table[384];
static int ctype_ready;

static void ctype_build(void) {
    if (ctype_ready) return;

    for (int c = 0; c < 256; c++) {
        unsigned short f = 0;
        int up = (c >= 'a' && c <= 'z') ? c - 32 : c;

        if (c >= 'A' && c <= 'Z') f |= C_UPPER | C_ALPHA;
        if (c >= 'a' && c <= 'z') f |= C_LOWER | C_ALPHA;
        if (c >= '0' && c <= '9') f |= C_DIGIT;
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
            (c >= 'A' && c <= 'F')) f |= C_XDIGIT;
        if (c == ' ' || (c >= 0x09 && c <= 0x0d)) f |= C_SPACE;
        if (c == ' ' || c == '\t') f |= C_BLANK;
        if (c < 0x20 || c == 0x7f) f |= C_CNTRL;
        if (c >= 0x20 && c < 0x7f) f |= C_PRINT;
        if (c > 0x20 && c < 0x7f) f |= C_GRAPH;
        if (f & C_ALPHA || f & C_DIGIT) f |= C_ALNUM;
        if ((f & C_GRAPH) && !(f & C_ALNUM)) f |= C_PUNCT;

        ctype_table[128 + c] = f;
        upper_table[128 + c] = up;
    }
    /* Indices -128..-1: glibc leaves these unclassified for a plain ASCII
       locale, and passing a negative char there is undefined anyway. */
    for (int i = 0; i < 128; i++) {
        ctype_table[i] = 0;
        upper_table[i] = i - 128;
    }
    ctype_ready = 1;
}

const unsigned short **__ctype_b_loc(void) {
    static const unsigned short *p;
    ctype_build();
    p = ctype_table + 128;
    return &p;
}

const int **__ctype_toupper_loc(void) {
    static const int *p;
    ctype_build();
    p = upper_table + 128;
    return &p;
}

/* errno is per-thread in glibc; the payload is single-threaded, so one word
   is the whole story. */
static int shim_errno;
int *__errno_location(void) { return &shim_errno; }

/* gcc emits this for __builtin_clrsb on 64-bit values. */
int __clrsbdi2(long x) {
    unsigned long v = (unsigned long)(x < 0 ? ~x : x);
    int n = 0;
    for (int i = 62; i >= 0; i--) {
        if (v & (1UL << i)) break;
        n++;
    }
    return n;
}

/* ---------------------------------------------------------- strings ----- */

static int lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

int strcasecmp(const char *a, const char *b) {
    while (*a && lower((unsigned char)*a) == lower((unsigned char)*b)) { a++; b++; }
    return lower((unsigned char)*a) - lower((unsigned char)*b);
}

int strncasecmp(const char *a, const char *b, size_t n) {
    while (n && *a && lower((unsigned char)*a) == lower((unsigned char)*b)) { a++; b++; n--; }
    if (!n) return 0;
    return lower((unsigned char)*a) - lower((unsigned char)*b);
}

char *strdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

/* strtok keeps state between calls by design; single-threaded, so a file
   static is faithful to the standard behaviour here. */
static char *strtok_save;

char *strtok(char *s, const char *delim) {
    if (!s) s = strtok_save;
    if (!s) return NULL;

    while (*s && strchr(delim, *s)) s++;
    if (!*s) { strtok_save = NULL; return NULL; }

    char *start = s;
    while (*s && !strchr(delim, *s)) s++;
    if (*s) { *s = 0; strtok_save = s + 1; }
    else strtok_save = NULL;
    return start;
}

char *strerror(int e) {
    (void)e;
    return (char *)"error";
}

/* ---------------------------------------------------------- numbers ----- */

/* abs() already lives in shim.c. */

int atoi(const char *s) {
    int sign = 1, v = 0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-') { sign = -1; s++; }
    else if (*s == '+') s++;
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return v * sign;
}

unsigned long strtoul(const char *s, char **end, int base) {
    unsigned long v = 0;
    while (*s == ' ' || *s == '\t') s++;
    if (base == 0) {
        if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
        else if (s[0] == '0') base = 8;
        else base = 10;
    } else if (base == 16 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
    }
    for (;;) {
        int c = (unsigned char)*s, d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'z') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'Z') d = c - 'A' + 10;
        else break;
        if (d >= base) break;
        v = v * (unsigned long)base + (unsigned long)d;
        s++;
    }
    if (end) *end = (char *)s;
    return v;
}

/* ---------------------------------------------------------- sscanf ------ */

/* The conversions ReARMed actually uses: %d %u %x %X %c %s %[...] and
 * literal/whitespace matching, all with optional width and '*' suppression.
 *
 * Verified against glibc by tools/sscanftest.c on the real format strings and
 * real cue/SYSTEM.CNF text. That test found three defects that the glibc-linked
 * host harness could never have shown, because shimext.c does not run there:
 *
 *   1. %X (uppercase) was not accepted at all, so "%02X", "%08X" and "%3X"
 *      returned 0. cheat.c and the CD BOOT parsing use the uppercase form.
 *   2. Scansets were unimplemented. cdriso.c parses DATAFILE/FILE lines with
 *      DATAFILE "%[^"]" #%d %8s -- without scansets that yields ZERO fields, so
 *      the image name never gets read and the disc looks unreadable.
 *   3. End-of-input returned 0 instead of EOF. C requires EOF when input runs
 *      out before the first conversion, and callers use `== EOF` to tell "no
 *      more lines" from "line did not match".
 *
 * Anything still unsupported breaks out rather than pretending to have parsed,
 * because a cue misparsed into plausible numbers surfaces as track offsets
 * wrong by a few sectors -- far harder to spot than a clean failure.
 */
int sscanf(const char *str, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int assigned = 0;
    int eof_seen = 0;
    const char *s = str;

    while (*fmt) {
        if (*fmt == ' ' || *fmt == '\t' || *fmt == '\n') {
            while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') s++;
            fmt++;
            continue;
        }
        if (*fmt != '%') {
            if (!*s) { eof_seen = 1; break; }
            if (*s != *fmt) break;
            s++; fmt++;
            continue;
        }

        fmt++;                                  /* past '%' */
        int width = 0, suppress = 0;
        if (*fmt == '*') { suppress = 1; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');

        char conv = *fmt++;
        if (conv == 'd' || conv == 'u' || conv == 'x' || conv == 'X') {
            int base = (conv == 'x' || conv == 'X') ? 16 : 10;
            while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') s++;
            if (!*s) { eof_seen = 1; break; }
            int neg = 0;
            if (conv == 'd' && (*s == '-' || *s == '+')) { neg = (*s == '-'); s++; }
            const char *start = s;
            unsigned long v = 0;
            int n = 0;
            for (;;) {
                int c = (unsigned char)*s, d;
                if (c >= '0' && c <= '9') d = c - '0';
                else if (base == 16 && c >= 'a' && c <= 'f') d = c - 'a' + 10;
                else if (base == 16 && c >= 'A' && c <= 'F') d = c - 'A' + 10;
                else break;
                if (width && n >= width) break;
                v = v * (unsigned long)base + (unsigned long)d;
                s++; n++;
            }
            if (s == start) break;              /* nothing matched */
            if (!suppress) {
                int *out = va_arg(ap, int *);
                *out = neg ? -(int)v : (int)v;
                assigned++;
            }
        } else if (conv == 'c') {
            if (!*s) { eof_seen = 1; break; }
            if (!suppress) { *va_arg(ap, char *) = *s; assigned++; }
            s++;
        } else if (conv == 's') {
            while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') s++;
            if (!*s) { eof_seen = 1; break; }
            char *out = suppress ? NULL : va_arg(ap, char *);
            int n = 0;
            while (*s && *s != ' ' && *s != '\t' && *s != '\n' && *s != '\r') {
                if (width && n >= width) break;
                if (out) out[n] = *s;
                s++; n++;
            }
            if (out) { out[n] = 0; assigned++; }
        } else if (conv == '[') {
            /* Scanset. Unlike %s this does NOT skip leading whitespace and
               does NOT stop at whitespace -- "%[^"]" is expected to swallow
               "disc image.bin", spaces included, up to the closing quote. */
            int negate = 0;
            if (*fmt == '^') { negate = 1; fmt++; }

            const char *set = fmt;
            /* A ']' immediately after '[' or '[^' is a literal member. */
            if (*fmt == ']') fmt++;
            while (*fmt && *fmt != ']') fmt++;
            const char *set_end = fmt;
            if (*fmt == ']') fmt++;             /* past the closing ']' */

            if (!*s) { eof_seen = 1; break; }

            char *out = suppress ? NULL : va_arg(ap, char *);
            int n = 0;
            while (*s) {
                int c = (unsigned char)*s, in_set = 0;
                for (const char *q = set; q < set_end; q++) {
                    /* a-z style ranges, but not a leading or trailing '-' */
                    if (q[0] == '-' && q > set && q + 1 < set_end) {
                        if (c >= (unsigned char)q[-1] && c <= (unsigned char)q[1]) {
                            in_set = 1; break;
                        }
                    } else if (c == (unsigned char)*q) {
                        in_set = 1; break;
                    }
                }
                if (negate) in_set = !in_set;
                if (!in_set) break;
                if (width && n >= width) break;
                if (out) out[n] = *s;
                s++; n++;
            }
            if (n == 0) break;                  /* matched nothing -> failure */
            if (out) { out[n] = 0; assigned++; }
        } else if (conv == '%') {
            if (!*s) { eof_seen = 1; break; }
            if (*s != '%') break;
            s++;
        } else {
            break;                              /* unsupported conversion */
        }
    }

    va_end(ap);
    /* C: EOF if input ran out before the first successful conversion. */
    if (assigned == 0 && eof_seen) return -1;
    return assigned;
}

/* ---------------------------------------------------------- misc -------- */

void abort(void) {
    klog("shim: abort() called -- emulator core gave up\n");
    for (;;) { }
}

void perror(const char *s) {
    klog("shim: perror: ");
    klog(s ? s : "(null)");
    klog("\n");
}

int getchar(void) { return -1; }

/* ReARMed calls setvbuf on the CD image handle to choose a buffer size; the
   shim reads through sceKernelRead with no buffering layer, so accepting and
   ignoring it is correct rather than merely convenient. */
int setvbuf(FILE *f, char *buf, int mode, size_t size) {
    (void)f; (void)buf; (void)mode; (void)size;
    return 0;
}
