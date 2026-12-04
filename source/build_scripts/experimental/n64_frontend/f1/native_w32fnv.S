# LUAp0rt RC1 F1 (Claude 2026-11-28) -- native slice hash for the launch shell.
#
# void lp_w32fnv(const uint8_t *p /* rdi */, uint64_t n /* rsi */, uint64_t *out /* rdx */)
#
# Exactly the shell's Lua w32fnv: 64-bit FNV-1a over little-endian 32-bit words, the 1..3 trailing bytes packed
# little-endian into one last word. Writes the 64-bit hash to *out (and leaves it in rax). Leaf function: no calls,
# no stack, no data, no relocations, general-purpose registers only, position-independent -- it runs from wherever
# the shell copies it (the JIT slot's never-overwritten tail, next to the pristine memcmp).
#
# Why it exists: the RC1 shell hashed the 2,264,912-byte bundle in Lua with one read32 call per word (566,228 calls);
# each call leaves Lua heap the shell may not collect (CE-108255-1), so the heap reached 67.7 MB and took 24 MiB of
# flexible memory, and the N64 image (25.6 MiB RW) could not map its data on the first PS5 (2026-11-28 05:17:38).

        .text
        .globl  lp_w32fnv
lp_w32fnv:
        movabsq $0xCBF29CE484222325, %rax       # FNV offset basis
        movabsq $0x00000100000001B3, %r8        # FNV prime
        movq    %rsi, %rcx
        shrq    $2, %rcx                        # whole words
        jz      2f
1:      movl    (%rdi), %r9d                    # zero-extends to r9
        xorq    %r9, %rax
        imulq   %r8, %rax
        addq    $4, %rdi
        decq    %rcx
        jnz     1b
2:      andl    $3, %esi                        # trailing bytes
        jz      4f
        xorl    %r9d, %r9d
        xorl    %ecx, %ecx                      # shift 0, 8, 16
3:      movzbl  (%rdi), %r10d
        shlq    %cl, %r10
        orq     %r10, %r9
        incq    %rdi
        addl    $8, %ecx
        decl    %esi
        jnz     3b
        xorq    %r9, %rax
        imulq   %r8, %rax
4:      movq    %rax, (%rdx)
        ret
