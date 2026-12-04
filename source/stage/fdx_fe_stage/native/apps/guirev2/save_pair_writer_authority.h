/* save_pair_writer_authority.h -- Phase 3D1 compile-time authority gate.
 *
 * Default-OFF gate guarding the Phase 3D1 real-mirror writer
 * (save_pair_mirror_write.c). Any shipping build that attempts to
 * activate real USB save mirroring must set:
 *   (a) GUIREV2_REAL_MIRROR_WRITER_AUTHORITY=1 (this flag),
 *   (b) GUIREV2_REAL_MIRROR_WRITER_IMPL=1      (writer exists -- YES,
 *                                               2026-11-17, as a library
 *                                               TU; still NOT reachable
 *                                               from the frontend in
 *                                               default builds),
 *   (c) GUIREV2_REAL_MIRROR_WRITER_OPERATOR_ACK=1 (operator ack -- still
 *                                               NOT provided; requires
 *                                               separately approved
 *                                               first-experiment authorization).
 *
 * All three MUST be set together or compilation refuses. This preserves
 * the four-confirmation Phase 3D0 contract at build time:
 *   * Explicit authorization for the Phase 3D1 writer.
 *   * /savedata0/gba/* remains authoritative (writer is READ-ONLY there).
 *   * Overwrite=REFUSE (writer refuses any existing mirror).
 *   * Acceptance of any remaining documented first-experiment limitations.
 *
 * Callers never read these macros directly; use the inline accessor below.
 * mirror_write_enabled / real_mirror_enabled banners stay hard-coded 0
 * everywhere else -- this header neither flips those nor references them.
 *
 * Phase 3D1 WRITER STATUS (2026-11-17):
 *   The writer library exists and is exercised only from hosted
 *   save_harness scenarios, which set a hosted-only test seam in
 *   save_pair_mirror_write.c. Default HW builds get IMPL=0; the
 *   writer still refuses with LPSMW_REFUSE_AUTHORITY before any
 *   syscall even if a caller drives it, because the accessor below
 *   returns 0.
 *
 * Phase 3D0.5 FIX2C-C HW-qualified 2026-11-16.
 */
#ifndef LUAPORT_SAVE_PAIR_WRITER_AUTHORITY_H
#define LUAPORT_SAVE_PAIR_WRITER_AUTHORITY_H

/* All three default to 0. NEVER override any of these without a separate
 * operator authorization -- the compile-time refusal below enforces this. */
#ifndef GUIREV2_REAL_MIRROR_WRITER_AUTHORITY
#  define GUIREV2_REAL_MIRROR_WRITER_AUTHORITY 0
#endif
#ifndef GUIREV2_REAL_MIRROR_WRITER_IMPL
#  define GUIREV2_REAL_MIRROR_WRITER_IMPL 0
#endif
#ifndef GUIREV2_REAL_MIRROR_WRITER_OPERATOR_ACK
#  define GUIREV2_REAL_MIRROR_WRITER_OPERATOR_ACK 0
#endif

/* Compile-time expected ack token (16-char lowercase hex of FNV-1a 64
 * over the operator-approved identity tuple). Default empty: an empty
 * expected token refuses at runtime BEFORE reading the ack side-file.
 * A real-mirror-enabled build sets this via
 *   -DGUIREV2_REAL_MIRROR_WRITER_EXPECTED_ACK_TOKEN='"<16-hex>"'
 * NOT a cryptographic proof: this is a binding check that the ack
 * side-file was produced for the exact approved experiment. */
#ifndef GUIREV2_REAL_MIRROR_WRITER_EXPECTED_ACK_TOKEN
#  define GUIREV2_REAL_MIRROR_WRITER_EXPECTED_ACK_TOKEN ""
#endif

/* Compile-time operator-approved generation id (Phase 3D1 FIX2, 2026-11-17).
 *
 * The pre-FIX2 writer context used a time-derived generation computed in
 * main.c at the moment of invocation. That value could never match an
 * acknowledgment side-file provisioned at operator-approval time, so a
 * well-formed first real-mirror experiment refused with LPAK_REFUSE_
 * GENERATION even when every other gate passed (operator HW evidence
 * 2026-11-17: ccb1aa09 candidate, writer_rc=17 ack_status=11).
 *
 * FIX2 binds the writer context's generation to this compile-time
 * constant. The accessor is consumed by main.c when it assembles the
 * writer context; the writer itself does not read this macro, it reads
 * ctx->generation_id, which is the value that is also written into the
 * pair manifest (step 11) and compared against the ack side-file
 * (step 6b). This preserves operator directive #10: the SAME
 * generation is used for acknowledgment comparison, manifest
 * commitment, and banner report.
 *
 * Default 0ULL. A real-mirror-enabled build sets this via:
 *   -DGUIREV2_REAL_MIRROR_WRITER_GENERATION_ID=0x380ab10442e6e323ULL
 * (the Makefile appends the ULL suffix; the operator passes the bare
 * 16-hex value).
 *
 * NOT a cryptographic proof: this is a binding check that the writer
 * is producing output for the exact approved experiment. */
#ifndef GUIREV2_REAL_MIRROR_WRITER_GENERATION_ID
#  define GUIREV2_REAL_MIRROR_WRITER_GENERATION_ID 0ULL
#endif

/* Compile-time refusal: authority=1 requires BOTH the writer-impl=1 AND the
 * operator-ack=1 to be on. A build that defines authority=1 alone (or with
 * only one of the two paired flags) is a bug.
 *
 * Today neither IMPL nor ACK exists, so authority=1 ALWAYS fails here. */
#if GUIREV2_REAL_MIRROR_WRITER_AUTHORITY != 0
#  if GUIREV2_REAL_MIRROR_WRITER_IMPL == 0
#    error "GUIREV2_REAL_MIRROR_WRITER_AUTHORITY=1 requires GUIREV2_REAL_MIRROR_WRITER_IMPL=1 (set when save_pair_mirror_write.c is linked into the build -- Phase 3D1)."
#  endif
#  if GUIREV2_REAL_MIRROR_WRITER_OPERATOR_ACK == 0
#    error "GUIREV2_REAL_MIRROR_WRITER_AUTHORITY=1 requires GUIREV2_REAL_MIRROR_WRITER_OPERATOR_ACK=1 (no separately approved operator ack today -- Phase 3D1 writer is NOT AUTHORIZED for real USB save mirroring)."
#  endif
/* FIX2 (Phase 3D1): authority=1 ALSO requires a nonzero operator-approved
 * generation id. A build that leaves GENERATION_ID at its 0ULL default
 * would hit LPSMW_REFUSE_INPUT at runtime (writer step 0 rejects
 * generation_id==0), masquerading as an input validation error when the
 * real defect is the build's generation-binding contract. Refusing
 * compilation here is the correct surface. */
#  if !(GUIREV2_REAL_MIRROR_WRITER_GENERATION_ID)
#    error "GUIREV2_REAL_MIRROR_WRITER_AUTHORITY=1 requires a nonzero GUIREV2_REAL_MIRROR_WRITER_GENERATION_ID (Phase 3D1 FIX2 operator-bound generation; the 64-bit value must match the operator-approved ack side-file)."
#  endif
#endif

/* Runtime accessor: the sole surface that reads the macro. Always returns
 * 0 in every build this project can compile today. */
static inline int luaport_save_pair_writer_authority_enabled(void) {
    return (GUIREV2_REAL_MIRROR_WRITER_AUTHORITY != 0) ? 1 : 0;
}

/* Diagnostic string for banners. Always "DISABLED" in shippable builds. */
static inline const char *luaport_save_pair_writer_authority_name(void) {
    return (GUIREV2_REAL_MIRROR_WRITER_AUTHORITY != 0) ? "AUTHORIZED" : "DISABLED";
}

/* Expected ack token (compile-time string literal). Empty in default
 * builds; the writer refuses runtime ack when empty. */
static inline const char *luaport_save_pair_writer_expected_ack_token(void) {
    return GUIREV2_REAL_MIRROR_WRITER_EXPECTED_ACK_TOKEN;
}

/* Operator-approved generation id (FIX2). Zero in default builds and in
 * AUTHORITY=0 diagnostic builds. AUTHORITY=1 builds cannot compile with
 * zero here (compile-time refusal above). main.c uses this ONLY when
 * AUTHORITY=1 is in effect; AUTHORITY=0 diagnostic builds keep their
 * existing time-derived fallback so the writer reaches the AUTHORITY
 * gate and refuses there (preserves HW DRYRUN FIX1 banner behavior). */
static inline unsigned long long luaport_save_pair_writer_expected_generation_id(void) {
    return (unsigned long long)(GUIREV2_REAL_MIRROR_WRITER_GENERATION_ID + 0ULL);
}

#endif /* LUAPORT_SAVE_PAIR_WRITER_AUTHORITY_H */
