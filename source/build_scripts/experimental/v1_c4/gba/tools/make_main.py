"""V1_C4 GBA consumer main.c = post_rc1/gba_a2/main.c (the shipped GBA_A2 image's main, read only) + fix S3, every
addition inside `#if GBA_V1C4_S3` (default 0): with the switch off the preprocessed source is the A2 source, so the build
must reproduce the shipped GBA_A2 image 3daa8b6c byte for byte (build_gba_v1c4.sh, step OFF).

S3 (Claude Opus 5.5, 2026-11-30, operator: "Implement rejected-save protection. Preserve the original save and associated
metadata before allowing replacement. Prevent destructive overwrite if preservation fails. Never overwrite an existing
recovery copy."): before the FIRST commit that would replace a save whose restore was REJECTED (restore_state == 2), the
rejected pair is copied to <ID>.sav.rejectedN / <ID>.hdr.rejectedN, N = 1..9 the first for which NEITHER exists, and each
copy is read back and compared. Any failure -> no commit (the rejected file stays exactly as it is).
Usage: make_main.py <gba_a2/main.c> <out main.c>"""
import hashlib, sys

src, dst = sys.argv[1], sys.argv[2]
s = open(src, encoding="utf-8", newline="").read()
assert hashlib.sha256(s.encode()).hexdigest()[:8] == "%s" % hashlib.sha256(open(src, "rb").read()).hexdigest()[:8]
nl = "\r\n" if "\r\n" in s else "\n"


def once(old, new):
    global s
    o, n = old.replace("\n", nl), new.replace("\n", nl)
    assert s.count(o) == 1, f"anchor not unique ({s.count(o)}): {old[:70]!r}"
    s = s.replace(o, n)


B, E = "/* V1_C4 BEGIN (S3) */\n", "/* V1_C4 END */\n"
S3 = B + r'''#ifndef GBA_V1C4_S3
#define GBA_V1C4_S3 0
#endif
#if GBA_V1C4_S3
/* V1_C4 S3: keep a REJECTED save before the first commit that would replace it. Same window discipline as
 * gba_savefile_commit: ONE function holds the window (begin -> s3_inside -> end); s3_inside may return from anywhere.
 * N = 1..9, the first for which NEITHER <ID>.sav.rejectedN NOR <ID>.hdr.rejectedN exists: a recovery copy is never
 * overwritten. Every copy is read back and compared (FNV-1a + length). Non-zero = the caller must NOT commit. */
static unsigned int s3_fnv(unsigned int h, const unsigned char *p, size_t n) { while (n--) { h ^= *p++; h *= 0x01000193u; } return h; }
static int s3_exists(const char *p) { FILE *f = fopen(p, "rb"); if (!f) return 0; fclose(f); return 1; }
static int s3_copy(const char *src, const char *dst, unsigned *bytes)   /* 0 copied + verified, 1 src absent, <0 failed */
{
    unsigned char buf[4096]; FILE *in, *out; size_t n; unsigned int h1 = 0x811C9DC5u, h2 = 0x811C9DC5u; unsigned total = 0, back = 0;
    in = fopen(src, "rb");
    if (!in) return 1;
    out = fopen(dst, "wb");
    if (!out) { fclose(in); return -1; }
    while ((n = fread(buf, 1, sizeof buf, in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) { fclose(in); fflush(out); fclose(out); return -2; }
        h1 = s3_fnv(h1, buf, n); total += (unsigned)n;
        if (total > 0x40000u) { fclose(in); fflush(out); fclose(out); return -3; }   /* no GBA save is this large */
    }
    fclose(in);
    if (fflush(out) != 0) { fclose(out); return -4; }   /* fflush BEFORE fclose: the shim reports write errors only here */
    fclose(out);
    in = fopen(dst, "rb");
    if (!in) return -5;
    while ((n = fread(buf, 1, sizeof buf, in)) > 0) { h2 = s3_fnv(h2, buf, n); back += (unsigned)n; }
    fclose(in);
    if (back != total || h2 != h1) return -6;
    *bytes = total;
    return 0;
}
static int s3_inside(void)
{
    char sav[64], hdr[64], ds[80], dh[80]; unsigned k, nb = 0, nh = 0; int rc;
    if (!gba_save_name_sav(sav, sizeof sav) || !gba_save_name_hdr(hdr, sizeof hdr)) return -10;
    if (!s3_exists(sav)) return 0;                                    /* nothing on disk: nothing to keep */
    for (k = 1u; k <= 9u; k++) {
        snprintf(ds, sizeof ds, "%s.rejected%u", sav, k);
        snprintf(dh, sizeof dh, "%s.rejected%u", hdr, k);
        if (!s3_exists(ds) && !s3_exists(dh)) break;
    }
    if (k > 9u) return -11;                                           /* nine recovery copies exist: keep them all */
    rc = s3_copy(sav, ds, &nb);
    if (rc != 0) return rc == 1 ? -12 : rc;
    rc = s3_copy(hdr, dh, &nh);
    if (rc < 0) return rc;                                            /* rc 1: no .hdr on disk; the .sav copy stands */
    printf("M16C S3: the rejected save was kept as %s (%u B)%s%s\n", ds, nb, rc == 0 ? " and " : "", rc == 0 ? dh : "");
    return 0;
}
static int s3_keep_rejected(void)
{
    int rc, end;
    if (plat_savedata_begin_write() != 0) { printf("M16C S3: the read-write window was refused\n"); return -20; }
    rc = s3_inside();
    end = plat_savedata_end_write();
    if (rc != 0 || end != 0) printf("M16C S3: keeping the rejected save FAILED (rc %d, end rc %d)\n", rc, end);
    return (rc == 0 && end == 0) ? 0 : (rc ? rc : -21);
}
#endif
''' + E

once("static int m16c_session_fatal(struct ext_args *ext, int status, const char *head,",
     S3 + "static int m16c_session_fatal(struct ext_args *ext, int status, const char *head,")

once("""            } else {
                commit_tried = 1;

                /* gba_save_finish() re-measures the writer's OWN exit hash.""",
     """            } else
""" + B + """#if GBA_V1C4_S3
            if (restore_state == 2u && s3_keep_rejected() != 0) {
                /* S3: the rejected save could not be kept, so it is NOT replaced: this session's save changes are
                   not written and the file on disk stays exactly as it was. */
                klog("LUAport M16C: ***** THE SAVE ON DISK WAS REJECTED AND COULD NOT BE KEPT AS A RECOVERY COPY, SO "
                     "IT WAS NOT REPLACED. ***** This session's save changes were not written\\n");
            } else
#endif
""" + E + """            {
                commit_tried = 1;

                /* gba_save_finish() re-measures the writer's OWN exit hash.""")

# ---- V1_C4 fix S4 (Claude Opus 5.5, 2026-11-30): the save-id hand-over for the frontend's first-copy USB backup ----
# Every addition inside `#if GBA_V1C4_S4` (default 0), so step OFF still rebuilds the shipped GBA_A2 image byte for byte.
# The contract is N64 R4's (n64_frontend/backend/lpl_handoff.h): 16 bytes at launch-block offset 0x340 (the tracer
# record's unused trc_reserved -- asserted below), byte 0 cleared at entry, the id written once the save on disk is one
# this consumer vouches for; the frontend reads it only after a CLEAN return and checks the pair itself
# (save_first_copy.c: LGS1 header, ROM FNV, region length, payload FNV, not blank). The id is gba_save_id_copy()'s gs_id,
# the file name stem of /savedata0/gba/<ID>.sav, e.g. "AMTE_2C2D51F2". Handed over ONLY after a CLEAN session when
#   the restore LOADED the pair (validated by gba_restorefile) and the game did not change it (no window was opened:
#   the pair on disk is the one that was validated), or
#   THIS session committed a new pair (commit_state 1: written .sav first, .hdr last, by the hardware-proven writer).
# A rejected save (restore_state 2) that was not replaced, a failed commit, an erased save the writer refused, an
# unclean session: no id, so no backup of a pair this consumer cannot vouch for. Called before m16c_boundary(), while
# the identity is still latched (gba_session_end() step 4 clears it).
B4 = "/* V1_C4 BEGIN (S4) */\n"
S4 = B4 + r'''#ifndef GBA_V1C4_S4
#define GBA_V1C4_S4 0
#endif
#if GBA_V1C4_S4
#define S4_LPL_SAVE_ID 0x340u   /* lpl_handoff.h LPL_OFF_CONS_SAVE_ID: the frontend's first-copy backup reads it */
_Static_assert(__builtin_offsetof(struct lpl_block, trc_reserved) == S4_LPL_SAVE_ID &&
               sizeof(((struct lpl_block *)0)->trc_reserved) == 16u, "S4: the save-id slot is the tracer record's trc_reserved");
static void s4_handover(void)   /* gs_id + NUL; byte 0 last, so a partial id never reads as valid */
{
    char id[16];
    unsigned char *d = (unsigned char *)m16c_lpl + S4_LPL_SAVE_ID;
    unsigned n, i;
    gba_save_id_copy(id, (unsigned int)sizeof id);
    for (n = 0u; n < 15u && id[n]; n++) ;
    if (n == 0u || id[n]) { printf("M16C S4: no save id to hand over\n"); return; }
    for (i = 1u; i < n; i++) d[i] = (unsigned char)id[i];
    d[n] = 0u;
    d[0] = (unsigned char)id[0];
    printf("M16C S4: save id %s handed to the frontend (launch block 0x340) for its USB backup\n", id);
}
#endif
''' + E

once("static int m16c_session_fatal(struct ext_args *ext, int status, const char *head,",
     S4 + "static int m16c_session_fatal(struct ext_args *ext, int status, const char *head,")

once("""        m16c_lpl->res_session = 0;
        m16c_lpl->res_frames  = 0u;
        m16c_lpl->res_flags   = 0u;
""", """        m16c_lpl->res_session = 0;
        m16c_lpl->res_frames  = 0u;
        m16c_lpl->res_flags   = 0u;
""" + B4 + """#if GBA_V1C4_S4
        ((unsigned char *)m16c_lpl)[S4_LPL_SAVE_ID] = 0u;   /* no save id until this session vouches for one */
#endif
""" + E)

once("""            /* =============================================================
             * step 456b -- THE COMMIT-SIDE SRAM CAPTURE""",
     B4 + """#if GBA_V1C4_S4
            if (m16c_lpl && clean && ((restore_state == 1u && !modified) || commit_state == 1u))
                s4_handover();
#endif
""" + E + """            /* =============================================================
             * step 456b -- THE COMMIT-SIDE SRAM CAPTURE""")

open(dst, "w", encoding="utf-8", newline="").write(s)
print(f"main.c written: {len(s)} B, sha256 {hashlib.sha256(s.encode()).hexdigest()[:16]}, {s.count('V1_C4 BEGIN')} V1_C4 blocks")
