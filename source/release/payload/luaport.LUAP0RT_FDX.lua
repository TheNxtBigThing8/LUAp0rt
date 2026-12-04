-- ==========================================================================
-- LUAp0rt RC1 F2 (2026-11-28): F1 with the routine copied from SHELLCODE_SCRATCH (jit_memcpy runs in the compiler process,
-- which does not see main-process malloc(): F1 on the first PS5 copied 89 zero bytes and refused). See f2/mkshell_f2.py.
-- LUAp0rt RC1 F1 (2026-11-28): the bundle slices are hashed in NATIVE code after the slot is mapped, not in Lua
-- at startup. RC1's Lua hash (566,228 read32 calls) left 67.7 MB of Lua heap that took 24 MiB of flexible memory, so
-- the N64 image could not map its RW region on the first PS5 (exit -1002). Bundle unchanged; see f1/mkshell_f1.py.
-- ==========================================================================
-- LUAp0rt launch shell (REV3.14g1) -- frontend + consumer handoff
--
-- Loads ONE bundle (GBA consumer + frontend) and runs the session loop:
--
--   stage frontend -> enter -> it returns EXIT, or LAUNCH with a request in
--   the launch block -> reclaim its memory -> stage the consumer -> enter ->
--   it returns -> reclaim -> re-enter the frontend on the same game.
--
-- Derived from two hardware-proven scripts, kept as close to them as the job
-- allows:
--   * transport, log socket, userId resolution: the guirev2 single-image
--     launcher (REV3.3..REV3.13u2), verbatim.
--   * one reusable JIT slot of two adjacent mappings ending at H, image
--     placement at H - __data_start, RX readback gate, 1.5 s settle before
--     every native entry after the first, boot-RW reclaim, session video
--     record at ext +0x70..+0x88, flexible-memory logging, launch
--     containment: the generic System Picker shell u1f_shell.lua.in (U1F/U1G,
--     hardware-accepted 2026-10-06/07).
--
-- Deliberate differences from u1f_shell (see the G1 handoff):
--   * no availability rows and no handoff rows: the frontend is its own UI.
--     The shared state is the launch block (native/include/luaport_launch.h),
--     passed to every native in ext->dbg[0].
--   * each image is hashed ONCE in the received bundle at startup, and once
--     per stage in the RX mapping (the entry gate). u1f also re-hashed the
--     retained slice before every copy; a changed slice still fails the RX
--     gate, so entry safety is the same with half the read passes.
--   * a short settle after every native return, before its memory is
--     reclaimed.
--   * the frontend's memory is reclaimed only after a LAUNCH return, where it
--     has confirmed its worker threads are gone; not after the final EXIT.
--
-- G5 (REV3.16g5) -- flexible-memory lifecycle diagnostics, no control-flow
-- change: every SHELL FLEX line is byte-exact with a signed delta since the
-- previous probe and the Lua heap size; probes were added after every native
-- RETURN, after every RECLAIM, after every STAGE. SHELL FLEX CYCLE compares
-- every frontend entry with the first one.
-- G5a (REV3.16g5a) -- read-only correction after hardware run 1: the SHELL GC
-- "full collect" experiment crashed the host (CE-108255-1). This shell never
-- calls collectgarbage("collect"); the lua-heap field already in every FLEX
-- line answers the Lua-garbage-vs-native question.
-- G5c (REV3.16g5c) -- shell-Lua lifecycle repair after g5b hardware run 1
-- (verdict: 4 of 10 cycles, DEGRADING trip). Hardware pinned the per-cycle
-- Lua-heap growth to the per-STAGE w32fnv walk of the RX-staged image: each
-- read32 call accumulated ~78 B of Lua heap that the incremental collector
-- could not keep up with. g5c applies these changes with NO
-- collectgarbage("collect") and NO collectgarbage("step"):
--   (A) Phase-local scopes in the session loop: transients drop out of scope
--       at phase boundaries so the collector sees cleaner boundaries.
--   (C) Each image's staging plan (list of memcpy triples) and entry address
--       are precomputed ONCE at startup; stage() runs no per-call allocation,
--       and ext/sleep buffers are allocated ONCE and reset in place (reset_ext
--       / SLEEP_TS) rather than malloc'd per cycle.
--   (post-stage integrity gate, every stage, PRISTINE verifier) EVERY stage
--       copy is verified byte-for-byte against the retained bundle slice via
--       a PRISTINE memcmp copy that lives in the JIT slot's never-overwritten
--       tail. At init the shell copies memcmp bytes from the FE bundle slice
--       to slot_rx + PRISTINE_RX_OFF (= beyond the last byte any image writes)
--       and verifies the copy with a one-time w32fnv over the memcmp bytes
--       themselves (a few reads, negligible). stage() then makes ONE native
--       call to verifier_fn(img.entry, SHELLCODE_SCRATCH + img.off, img.len)
--       on every stage -- first or subsequent, FE or GBA. Returns 0 iff all
--       img.len bytes match. Same byte-for-byte gate as a full w32fnv.
--       Note: the OBSOLETE "companion-image memcmp" sketch is NOT used; it
--       assumed FE's memcmp bytes survive a GBA stage, but FE's memcmp at
--       slot+0x3ABAB is inside GBA's write range [0, 0x51110), so a GBA
--       stage would overwrite it. The pristine design side-steps this by
--       placing the verifier outside both images' write ranges.
--   Native bundle bytes are byte-identical to g5b.
-- G5 AUTO-CYCLE harness (mkbundle --auto-cycles N): the shell writes one record
-- into the launch block at start; the frontend and consumer then drive N
-- launch/return cycles themselves (frontend: its own input path; consumer: the
-- return chord after a frame budget) and the frontend exits by the chord
-- path. Real pad input cancels it. The product bundle (N = 0) is unchanged.
--
-- Sender (operator): tools/send.py <PS5_IP> <this .lua> <bundle .bin>
-- ==========================================================================

init_dlsym()
sceMsgDialogTerminate()

local LOG_PORT = 9027
local LOG_DEST = "127.0.0.1"

local function htons(p) return ((p << 8) | (p >> 8)) & 0xFFFF end

local function inet_addr(s)
    local a, b, c, d = s:match("(%d+)%.(%d+)%.(%d+)%.(%d+)")
    return (d << 24) | (c << 16) | (b << 8) | a
end

local function make_sockaddr_in(port, ip)
    local sa = malloc(16)
    for i = 0, 15 do write8(sa + i, 0) end
    write8(sa + 0, 16)                    -- sin_len
    write8(sa + 1, 2)                     -- sin_family = AF_INET
    write16(sa + 2, htons(port))          -- sin_port
    if ip then write32(sa + 4, inet_addr(ip)) end
    return sa
end

local log_sock = create_socket(AF_INET, SOCK_DGRAM, 0)
local log_sa   = make_sockaddr_in(LOG_PORT, LOG_DEST)

-- Shell log line on the same UDP socket the natives use (m0.lua.in:117-121).
-- pcall: a log line must never be able to stop the session.
local function ulog(m)
    if log_sock >= 0 then
        pcall(function() syscall.sendto(log_sock, m .. "\n", #m + 1, 0, log_sa, 16) end)
    end
end

ulog("=== LUAp0rt launch shell LUAP0RT_FDX -- frontend + consumer handoff")

-- =========================================================================
-- recv_blob() -- verbatim from the guirev2 launcher (m0.lua.in:300-389).
-- =========================================================================
local BLOB_PORT_LO, BLOB_PORT_HI = 9028, 9045
local BLOB_PORT = 9028

local function recv_blob()
    local sa2 = malloc(16)
    local en2 = malloc(4)
    local function htons2(p) return ((p << 8) | (p >> 8)) & 0xFFFF end

    local srv = create_socket(AF_INET, SOCK_STREAM, 0)
    if srv < 0 then error("blob: create_socket failed") end

    write32(en2, 1)
    syscall.setsockopt(srv, SOL_SOCKET, 0x0004, en2, 4)   -- SO_REUSEADDR

    local bound = -1
    for p = BLOB_PORT_LO, BLOB_PORT_HI do
        write8(sa2 + 1, AF_INET)
        write16(sa2 + 2, htons2(p))
        write32(sa2 + 4, INADDR_ANY)
        if syscall.bind(srv, sa2, 16) == 0 then bound = p; break end
    end
    if bound < 0 then
        syscall.close(srv)
        error("blob: no free port -- relaunch to clear leaked listeners")
    end
    BLOB_PORT = bound

    syscall.listen(srv, 1)

    local F_SETFL, O_NONBLOCK = 4, 4
    syscall.fcntl(srv, F_SETFL, O_NONBLOCK)

    local ts = malloc(16)
    write64(ts, 0); write64(ts + 8, 50 * 1000 * 1000)   -- 50ms
    local function okfd(v) return v ~= nil and v >= 0 and v < 0x80000000 end

    local cli = -1
    for _ = 1, 600 do
        cli = syscall.accept(srv, sa2, en2)
        if okfd(cli) then break end
        syscall.nanosleep(ts, 0)
    end
    if not okfd(cli) then
        syscall.close(srv)
        error("blob: no client within 30s")
    end
    syscall.fcntl(cli, F_SETFL, 0)

    local ackb = malloc(4)
    write8(ackb, 75)                    -- 'K'
    syscall.write(cli, ackb, 1)

    local maxsize, total = 0x400000, 0
    while total < maxsize do
        local n = syscall.read(cli, SHELLCODE_SCRATCH + total, maxsize - total)
        if n == 0 then break end
        if n < 0 then
            syscall.close(cli); syscall.close(srv); error("blob: read error")
        end
        total = total + n
    end
    syscall.close(cli)
    syscall.close(srv)
    if total == 0 then error("blob: nothing received") end
    return total
end

local blob_len = recv_blob()

-- ================================================================= DATA ====
-- Rendered by native/launcher/mkbundle.py from the two ELF/bin pairs.
local G1 = {
  BUILD = "LUAP0RT_FDX", BUNDLE_LEN = 2383952, BUNDLE_SHA256 = "8c9cc2e3b7ac46f0a49f055abf6bbc474e7f6d93bc03b250255f4ada688b4070",
  H = 0xc0000, PAGE = 0x4000, CHUNK = 0x40000, MAPS = 3, N_CONS = 5,
  FE = { id = "frontend", off = 2105712, len = 278240, data_start = 0x60000, bss_end = 0x298e90, place = 0x60000, fnv_hi = 0x2A8C1AA9, fnv_lo = 0xBA877F28, memcmp_off = 0x34f21, memcmp_size = 36 },
  CONS = {
    [0] = { id = "gba", off = 0, len = 337424, data_start = 0x60000, bss_end = 0x24bba0, place = 0x60000, fnv_hi = 0x66494F01, fnv_lo = 0xA25F64D2, memcmp_off = 0x80a6, memcmp_size = 36, clean = -610 },
    [1] = { id = "snes", off = 337424, len = 194128, data_start = 0x40000, bss_end = 0xdbc80, place = 0x80000, fnv_hi = 0x1AD66F8B, fnv_lo = 0xF29BCCD4, memcmp_off = 0x56e4, memcmp_size = 36, clean = -710 },
    [2] = { id = "psx", off = 531552, len = 347728, data_start = 0x70000, bss_end = 0x140530, place = 0x50000, fnv_hi = 0xDECC7078, fnv_lo = 0x2D863D93, memcmp_off = 0x2202, memcmp_size = 36, clean = -910, alt = 9 },
    [3] = { id = "n64", off = 879280, len = 769312, data_start = 0xc0000, bss_end = 0x19e3720, place = 0x0, fnv_hi = 0xE2560499, fnv_lo = 0xDA2DE635, memcmp_off = 0x46341, memcmp_size = 36, clean = -1010 },
    [9] = { id = "psx2x", off = 1648592, len = 457120, data_start = 0x80000, bss_end = 0x56f110, place = 0x40000, fnv_hi = 0x9D80B1C7, fnv_lo = 0xA171F273, memcmp_off = 0x2202, memcmp_size = 36, clean = -910 },
  },
}
local AUTO = { cycles = 0, dwell_ms = 4000, play_frames = 600 }

local function hx(v) return string.format("0x%X", v) end

local function stop_note(kind, why)
    ulog(string.format("SHELL RESULT %s%s", kind, why and (": " .. why) or ""))
    send_notification(string.format("LUAp0rt %s\n%s\n%s", G1.BUILD, kind, why or ""))
end

if blob_len ~= G1.BUNDLE_LEN then
    stop_note("REFUSED", string.format("bundle size %d, expected %d -- nothing executed", blob_len, G1.BUNDLE_LEN))
    return
end

-- 64-bit FNV-1a over little-endian 32-bit words (u1f_shell.lua.in:27-43,
-- mirrored by mkbundle.py).
local FNV_OFF = (0xCBF29CE4 << 32) | 0x84222325
local FNV_P   = 0x100000001B3
local function w32fnv(a, n)
    local h = FNV_OFF
    local full = n // 4
    for i = 0, full - 1 do
        h = (h ~ (read32(a + 4 * i) & 0xFFFFFFFF)) * FNV_P
    end
    local rem = n - full * 4
    if rem > 0 then
        local w = 0
        for j = 0, rem - 1 do w = w | ((read8(a + 4 * full + j) & 0xFF) << (8 * j)) end
        h = (h ~ w) * FNV_P
    end
    return (h >> 32) & 0xFFFFFFFF, h & 0xFFFFFFFF
end

local RUN = { fe = 0, cons = 0, natives = 0, copies = 0, settles = 0 }

-- FLEXIBLE-MEMORY PROBE (u1f_shell.lua.in:66-85): observation only.
-- G5 (REV3.16g5): byte-exact, with the signed delta since the previous probe,
-- the Lua heap size, and probes at EVERY shell step between two native entries
-- (return, reclaim, stage, GC) so the G4 loss that the MiB-rounded log could
-- only place "between images" is attributed to one step. The format keeps the
-- G4 substring "avail %d B (%d MiB)" so existing log readers still parse it.
local flex_fn, flex_buf = nil, malloc(8)
pcall(function()
    local a = dlsym(LIBKERNEL_HANDLE, "sceKernelAvailableFlexibleMemorySize")
    if type(a) == "number" and a ~= 0 then flex_fn = func_wrap(a) end
end)
local FLEX = { prev = nil, prev_where = "start", first_fe = nil, last_fe = nil }
local function flex_read()
    local rc, v
    if flex_fn then
        pcall(function()
            write64(flex_buf, 0)
            rc = flex_fn(flex_buf)
            v = read64(flex_buf)
        end)
    end
    if type(v) == "number" and v >= 0 then return v, rc end
    return nil, rc
end
local function lua_heap_kb()
    local ok, kb = pcall(collectgarbage, "count")
    return ok and kb or -1
end
local function flex(where)
    local v, rc = flex_read()
    local m
    if v then
        local d = FLEX.prev and (v - FLEX.prev) or 0
        m = string.format("rc %s avail %d B (%d MiB) delta %+d B since %s", tostring(rc), v, v >> 20, d, FLEX.prev_where)
        FLEX.prev, FLEX.prev_where = v, where
    else
        m = flex_fn and string.format("n/a (call failed, rc %s)", tostring(rc)) or "n/a (symbol unresolved)"
    end
    ulog(string.format("SHELL FLEX %s: %s; lua heap %d KB; fe %d cons %d natives %d", where, m, math.floor(lua_heap_kb()), RUN.fe, RUN.cons, RUN.natives))
    return v
end
-- One line per frontend entry: the same point of every cycle, so a loss that
-- accumulates shows as a growing "vs cycle 1" and a flat session shows ~0.
local function flex_cycle(v)
    if not v then return end
    if not FLEX.first_fe then FLEX.first_fe = v end
    ulog(string.format("SHELL FLEX CYCLE %d: at frontend entry %d B; vs cycle 1 %+d B; vs previous cycle %+d B",
                       RUN.fe, v, v - FLEX.first_fe, FLEX.last_fe and (v - FLEX.last_fe) or 0))
    FLEX.last_fe = v
end
-- G5a (REV3.16g5a, 2026-11-10): the previous "full collect" experiment crashed the
-- LUAp0rt host on hardware (CE-108255-1 at the 11th shell step, with the Lua heap at
-- ~18 MB -- see LUAPORT_REV3_16G5_HARDWARE_RUN1_VERDICT.md §3). collectgarbage("collect")
-- forces a mark-and-sweep across every C-userdata the shell creates through
-- write64/read64/malloc, and pcall cannot catch the SIGSEGV that walk produced. This
-- shell NEVER CALLS collectgarbage("collect"). The only collectgarbage call left is the
-- read-only "count" lookup inside lua_heap_kb(), which is what G4 already shipped and
-- hardware demonstrably accepted. The same question -- "is Lua garbage holding
-- flexible memory?" -- is answered by the "lua heap %d KB" field that every SHELL FLEX
-- line already prints: a growing heap across SHELL FLEX CYCLE lines means Lua garbage
-- is the culprit; a flat heap means the loss is native.
local function flex_gc_experiment()
    ulog(string.format("SHELL GC (stats only, no full collect on hardware -- see verdict run 1): lua heap %d KB", math.floor(lua_heap_kb())))
end

-- BOOT-RW RECLAIM symbols (u1f_shell.lua.in:87-95).
local br_sig, br_um = nil, nil
pcall(function()
    local a = dlsym(LIBKERNEL_HANDLE, "sigaction")
    if type(a) == "number" and a ~= 0 then br_sig = func_wrap(a) end
    local b = dlsym(LIBKERNEL_HANDLE, "munmap")
    if type(b) == "number" and b ~= 0 then br_um = func_wrap(b) end
end)
local br_act = malloc(32)

ulog(string.format("SHELL BUILD %s: bundle %d bytes (sha256 %s); frontend %d B at slot+%s, %d consumer image(s)",
                   G1.BUILD, blob_len, G1.BUNDLE_SHA256, G1.FE.len, hx(G1.FE.place), G1.N_CONS))
flex("STARTUP")

-- ============================================ BUNDLE + STATIC INVARIANTS ==
local IMAGES = { G1.FE }
for _, c in pairs(G1.CONS) do IMAGES[#IMAGES + 1] = c end

-- F1: the slice check moved below the pristine memcmp install (NATIVE SLICE HASH). Nothing before it runs bundle bytes.

local function pgup(v) return (v + G1.PAGE - 1) & ~(G1.PAGE - 1) end
local inv_bad = nil
if (G1.H + G1.CHUNK - 1) // G1.CHUNK ~= G1.MAPS then inv_bad = "H does not fit the slot" end
for _, m in ipairs(IMAGES) do
    if m.len > m.data_start then inv_bad = m.id .. " blob larger than __data_start" end
    if m.place % G1.PAGE ~= 0 or m.place < 0 then inv_bad = m.id .. " placement not page-aligned" end
    if m.place + pgup(m.len) > G1.H then inv_bad = m.id .. " code window reaches H" end
    if m.place + m.data_start ~= G1.H then inv_bad = m.id .. " RW region does not begin at slot + H" end
end
if inv_bad then stop_note("REFUSED", "invariant: " .. inv_bad .. " -- nothing executed") return end
for _, m in ipairs(IMAGES) do
    ulog(string.format("SHELL PLACEMENT %s at slot+%s: code [slot+%s, slot+%s), RW region [slot+%s, slot+%s)",
                       m.id, hx(m.place), hx(m.place), hx(m.place + m.len), hx(m.place + m.data_start), hx(m.place + m.bss_end)))
end

-- ============================================= JIT: ONE SLOT, ENDS AT H ==
-- u1f_shell.lua.in:243-297: MAPS adjacent mappings, the last one closing the
-- reservation exactly at H so the boot RW region at slot+H never overlaps it.
local bfd  = jit_malloc(8)
local rwfd = jit_malloc(8)
local rxfd = jit_malloc(8)
local rwa  = jit_malloc(8)
local rxa  = malloc(8)
local nm   = jit_malloc(8)
jit_write_buffer(nm, "lpg1")

local CHUNK = G1.CHUNK
local nmaps = G1.MAPS
local last_sz = G1.H - (nmaps - 1) * CHUNK
if last_sz <= 0 or last_sz > CHUNK or last_sz % G1.PAGE ~= 0 then
    stop_note("REFUSED", string.format("slot geometry: final mapping 0x%X does not close the reservation at H 0x%X", last_sz, G1.H)) return
end
local maps = {}
local jit_bad = nil
for i = 1, nmaps do
    local msz = (i < nmaps) and CHUNK or last_sz
    jit_write32(bfd, 0); jit_write32(rwfd, 0); jit_write32(rxfd, 0)
    jit_write64(rwa, 0); write64(rxa, 0)
    local rr = jit_sceKernelJitCreateSharedMemory(nm, msz, 7, bfd)
    local base_fd = jit_read32(bfd)
    if base_fd == 0 or base_fd == 0xFFFFFFFF then
        jit_bad = string.format("CreateSharedMemory mapping %d, ret=0x%X -- JIT pool exhausted; relaunch the host game", i, rr & 0xFFFFFFFF)
        break
    end
    jit_sceKernelJitCreateAliasOfSharedMemory(base_fd, PROT_READ | PROT_WRITE, rwfd)
    jit_sceKernelJitCreateAliasOfSharedMemory(base_fd, PROT_READ | PROT_EXECUTE, rxfd)
    local rw_fd, rx_fd = jit_read32(rwfd), jit_read32(rxfd)
    if rw_fd == 0 or rx_fd == 0 or rw_fd == 0xFFFFFFFF or rx_fd == 0xFFFFFFFF then
        jit_bad = string.format("CreateAliasOfSharedMemory mapping %d", i) break
    end
    jit_sceKernelJitMapSharedMemory(rw_fd, PROT_READ | PROT_WRITE, rwa)
    local rw = jit_read64(rwa)
    if rw == 0 then jit_bad = string.format("JitMapSharedMemory(RW) mapping %d", i) break end
    local mfd = jit_send_recv_fd(rx_fd, NEW_JIT_SOCK, NEW_MAIN_SOCK)
    if mfd < 0 then jit_bad = string.format("send_recv_fd mapping %d", i) break end
    sceKernelJitMapSharedMemory(mfd, PROT_READ | PROT_EXECUTE, rxa)
    local rx = read64(rxa)
    if rx == 0 then jit_bad = string.format("JitMapSharedMemory(RX) mapping %d", i) break end
    if i > 1 and rx ~= maps[i - 1].rx + maps[i - 1].size then
        jit_bad = string.format("non-adjacent mapping %d at 0x%X, expected 0x%X", i, rx, maps[i - 1].rx + maps[i - 1].size) break
    end
    maps[i] = { rw = rw, rx = rx, size = msz }
    ulog(string.format("SHELL JIT mapping %d/%d size 0x%X rw=0x%X rx=0x%X", i, nmaps, msz, rw, rx))
end
if jit_bad then stop_note("JIT FAIL", jit_bad .. " -- nothing executed") return end
local slot_rx = maps[1].rx
ulog(string.format("SHELL SLOT rx %s..%s (%d mappings; the reservation ends AT slot+H %s)",
                   hx(slot_rx), hx(slot_rx + G1.H), nmaps, hx(slot_rx + G1.H)))

-- PSX2X CONSOLE (EXPERIMENTAL, 2026-11-27): SLOT+H CHECK. Every image's boot maps its RW region at slot+H (address hint
-- first, MAP_FIXED fallback -- runtime/boot.inc). The wider slot moved that address, so prove the largest RW span is
-- unmapped before anything is staged, and refuse otherwise: no RW region may land on another object. Bounded: one
-- query per 16 KiB page, at most 2,048.
do
    local qa = dlsym(LIBKERNEL_HANDLE, "sceKernelQueryMemoryProtection")
    if type(qa) ~= "number" or qa == 0 then
        stop_note("REFUSED", "slot+H check: sceKernelQueryMemoryProtection unresolved -- nothing executed") return
    end
    local qmp, qs, qe, qp = func_wrap(qa), malloc(8), malloc(8), malloc(8)
    local span = 0
    for _, img in ipairs(IMAGES) do
        local s = pgup(img.bss_end - img.data_start)
        if s > span then span = s end
    end
    local a0, npages = slot_rx + G1.H, span // G1.PAGE
    if npages < 1 or npages > 2048 then
        stop_note("REFUSED", string.format("slot+H check: largest RW span 0x%X out of bounds -- nothing executed", span)) return
    end
    for i = 0, npages - 1 do
        local a = a0 + i * G1.PAGE
        write64(qs, 0) write64(qe, 0) write32(qp, 0)
        if qmp(a, qs, qe, qp) == 0 then
            stop_note("REFUSED", string.format("slot+H check: slot+%s (0x%X) is already mapped (0x%X..0x%X prot 0x%X); an image's RW region would land on it -- nothing executed",
                      hx(G1.H + i * G1.PAGE), a, read64(qs), read64(qe), read32(qp) & 0xFF)) return
        end
    end
    ulog(string.format("SHELL SLOT+H CHECK: [%s, %s) unmapped (%d pages queried, largest RW span 0x%X) -- no RW region can land on another object",
                       hx(a0), hx(a0 + span), npages, span))
end

-- ===================== G5c: PER-IMAGE STAGE PLANS + PRISTINE memcmp VERIFIER ==
-- Per-image staging plans (memcpy triples) and precomputed entry addresses so
-- stage() does no table allocation per call. The verifier is a PRISTINE copy
-- of memcmp (statically linked from runtime/shim.c into every image) placed in
-- the JIT slot's never-overwritten tail, i.e. past the last byte any image
-- writes. Picked from the FE bundle slice; position-independent (pure
-- arithmetic + pointer walk, no calls, no data refs), so it runs from any
-- RX address. Verified once at init with w32fnv over the memcmp bytes (a few
-- reads, negligible heap pressure). Used by stage() as the sole verifier for
-- EVERY stage.
local function build_stage_plan(img)
    local plan = {}
    local d0, d1 = img.place, img.place + img.len
    for i = 1, nmaps do
        local m0 = (i - 1) * CHUNK
        local lo2, hi2 = math.max(d0, m0), math.min(d1, m0 + maps[i].size)
        if hi2 - lo2 > 0 then
            plan[#plan + 1] = { dst = maps[i].rw + (lo2 - m0),
                                src = SHELLCODE_SCRATCH + img.off + (lo2 - d0),
                                len = hi2 - lo2 }
        end
    end
    return plan
end
for _, img in ipairs(IMAGES) do
    img.plan  = build_stage_plan(img)
    img.entry = slot_rx + img.place
    img.src   = SHELLCODE_SCRATCH + img.off
end

-- Compute the first slot byte past every image's write range; the pristine
-- memcmp lives there. If the slack between that address and H is too small
-- to hold memcmp, refuse to start (invariant failure).
local function pristine_slot_offset()
    local hi = 0
    for _, img in ipairs(IMAGES) do
        local e = img.place + img.len
        if e > hi then hi = e end
    end
    return hi
end
local PRISTINE_RX_OFF = pristine_slot_offset()
-- Use FE's memcmp bytes (size is identical across FE and GBA with the same
-- compiler flags, but pick one so the bundle source address is unambiguous).
local MC_SIZE = G1.FE.memcmp_size
if PRISTINE_RX_OFF + MC_SIZE > G1.H then
    stop_note("REFUSED", string.format("pristine memcmp slot does not fit: PRISTINE_RX_OFF 0x%X + MC_SIZE %d > H 0x%X", PRISTINE_RX_OFF, MC_SIZE, G1.H))
    return
end

-- Find the maps[] entry that holds the pristine slot offset and the RW alias
-- address to write memcmp bytes into.
local pristine_map_idx, pristine_in_map_off = nil, nil
do
    local acc = 0
    for i = 1, nmaps do
        local sz = maps[i].size
        if PRISTINE_RX_OFF >= acc and PRISTINE_RX_OFF < acc + sz then
            pristine_map_idx    = i
            pristine_in_map_off = PRISTINE_RX_OFF - acc
            if pristine_in_map_off + MC_SIZE > sz then
                stop_note("REFUSED", string.format("pristine memcmp crosses mapping %d boundary: in_off 0x%X + size %d > map size 0x%X", i, pristine_in_map_off, MC_SIZE, sz))
                return
            end
            break
        end
        acc = acc + sz
    end
end
if not pristine_map_idx then
    stop_note("REFUSED", string.format("pristine slot offset 0x%X does not land in any mapping", PRISTINE_RX_OFF))
    return
end

-- Copy memcmp bytes from the FE bundle slice to the pristine RX via its RW alias.
local pristine_rw = maps[pristine_map_idx].rw + pristine_in_map_off
local pristine_rx = slot_rx + PRISTINE_RX_OFF
local mc_src      = SHELLCODE_SCRATCH + G1.FE.off + G1.FE.memcmp_off
jit_memcpy(pristine_rw, mc_src, MC_SIZE)

-- Verify the pristine copy with a tiny w32fnv over just MC_SIZE bytes (the
-- expected value is computed from the bundle source). A mismatch here means the
-- RW/RX alias is broken for this slot; refuse to continue. F1: the bundle slices
-- (the frontend slice holds these bytes) are hashed right below, before the
-- verifier or any image is called.
local exp_hi, exp_lo = w32fnv(mc_src, MC_SIZE)
local obs_hi, obs_lo = w32fnv(pristine_rx, MC_SIZE)
if obs_hi ~= exp_hi or obs_lo ~= exp_lo then
    ulog(string.format("SHELL PRISTINE memcmp INSTALL FAILED: expected w32fnv %08X%08X, observed %08X%08X (slot+0x%X, %d bytes)",
                       exp_hi, exp_lo, obs_hi, obs_lo, PRISTINE_RX_OFF, MC_SIZE))
    stop_note("REFUSED", "pristine memcmp readback mismatch -- RW/RX alias not functional; nothing entered")
    return
end

-- The pristine bytes are proven correct. Wrap the RX address as the verifier.
local verifier_fn = func_wrap(pristine_rx)
ulog(string.format("SHELL PRISTINE memcmp INSTALLED at slot+0x%X (%d bytes, w32fnv %08X%08X) -- used as the sole post-stage verifier",
                   PRISTINE_RX_OFF, MC_SIZE, exp_hi, exp_lo))

-- ============================== F1 (2026-11-28): NATIVE SLICE HASH, then the bundle check ==
-- f1/native_w32fnv.S: lp_w32fnv(p, n, out) = the w32fnv above, in 89 bytes of position-independent leaf code. It lives
-- 16-byte aligned past the pristine memcmp, in the slot tail no stage writes. Before it is ever called its bytes are
-- proven in Lua (23 read32 calls) and it is self-tested twice; then it hashes every bundle slice in one native call
-- each, so the check costs a few hundred bytes of Lua heap instead of RC1's 67 MB.
local NF_CODE = {
    0x48, 0xB8, 0x25, 0x23, 0x22, 0x84, 0xE4, 0x9C, 0xF2, 0xCB, 0x49, 0xB8, 0xB3, 0x01, 0x00, 0x00,
    0x00, 0x01, 0x00, 0x00, 0x48, 0x89, 0xF1, 0x48, 0xC1, 0xE9, 0x02, 0x74, 0x13, 0x44, 0x8B, 0x0F,
    0x4C, 0x31, 0xC8, 0x49, 0x0F, 0xAF, 0xC0, 0x48, 0x83, 0xC7, 0x04, 0x48, 0xFF, 0xC9, 0x75, 0xED,
    0x83, 0xE6, 0x03, 0x74, 0x20, 0x45, 0x31, 0xC9, 0x31, 0xC9, 0x44, 0x0F, 0xB6, 0x17, 0x49, 0xD3,
    0xE2, 0x4D, 0x09, 0xD1, 0x48, 0xFF, 0xC7, 0x83, 0xC1, 0x08, 0xFF, 0xCE, 0x75, 0xEC, 0x4C, 0x31,
    0xC8, 0x49, 0x0F, 0xAF, 0xC0, 0x48, 0x89, 0x02, 0xC3,
}
local NF_SIZE, NF_FNV_HI, NF_FNV_LO = 89, 0x14D6E593, 0x7036AFCC     -- w32fnv of the 89 bytes
local NF_KAT_HI, NF_KAT_LO = 0xDF4FD334, 0x20A033C7                          -- w32fnv of the first 88 bytes
local NF_RX_OFF = (PRISTINE_RX_OFF + MC_SIZE + 15) & ~15
if #NF_CODE ~= NF_SIZE or NF_RX_OFF + NF_SIZE > G1.H then
    stop_note("REFUSED", string.format("native hash slot does not fit: slot+0x%X + %d > H 0x%X -- nothing entered", NF_RX_OFF, #NF_CODE, G1.H))
    return
end
local nf_rw = nil
do
    local acc = 0
    for i = 1, nmaps do
        local sz = maps[i].size
        if NF_RX_OFF >= acc and NF_RX_OFF < acc + sz then
            if NF_RX_OFF - acc + NF_SIZE > sz then
                stop_note("REFUSED", string.format("native hash crosses mapping %d boundary at slot+0x%X -- nothing entered", i, NF_RX_OFF))
                return
            end
            nf_rw = maps[i].rw + (NF_RX_OFF - acc)
            break
        end
        acc = acc + sz
    end
end
if not nf_rw then
    stop_note("REFUSED", string.format("native hash offset slot+0x%X does not land in any mapping -- nothing entered", NF_RX_OFF))
    return
end
-- F2: jit_memcpy reads its source in the compiler process, which sees SHELLCODE_SCRATCH (every image copy reads it) but not
-- main-process malloc() (F1 on the first PS5: 89 zero bytes arrived, readback 7B3F9BDD2F14BC67, refused). The routine is
-- staged in the scratch tail past the bundle, inside the 0x400000 the receive loop uses, and copied from there.
local NF_SCR_OFF = (G1.BUNDLE_LEN + 15) & ~15
if NF_SCR_OFF + NF_SIZE > 0x400000 then
    stop_note("REFUSED", string.format("native hash staging at scratch+0x%X does not fit below 0x400000 -- nothing entered", NF_SCR_OFF))
    return
end
local nf_src = SHELLCODE_SCRATCH + NF_SCR_OFF
for i = 1, NF_SIZE do write8(nf_src + i - 1, NF_CODE[i]) end
jit_memcpy(nf_rw, nf_src, NF_SIZE)
local nf_rx = slot_rx + NF_RX_OFF
do
    local ih, il = w32fnv(nf_rx, NF_SIZE)
    if ih ~= NF_FNV_HI or il ~= NF_FNV_LO then
        ulog(string.format("SHELL NATIVE HASH INSTALL FAILED: expected w32fnv %08X%08X, observed %08X%08X (slot+0x%X, %d bytes)",
                           NF_FNV_HI, NF_FNV_LO, ih, il, NF_RX_OFF, NF_SIZE))
        stop_note("REFUSED", "native hash readback mismatch -- nothing entered")
        return
    end
end
local nf_fn, nf_out = func_wrap(nf_rx), malloc(16)
local function native_fnv(a, n)
    write64(nf_out, 0)
    nf_fn(a, n, nf_out)
    return read32(nf_out + 4) & 0xFFFFFFFF, read32(nf_out) & 0xFFFFFFFF
end
do
    local h1, l1 = native_fnv(nf_src, NF_SIZE)
    local h2, l2 = native_fnv(nf_src, NF_SIZE - 1)
    if h1 ~= NF_FNV_HI or l1 ~= NF_FNV_LO or h2 ~= NF_KAT_HI or l2 ~= NF_KAT_LO then
        ulog(string.format("SHELL NATIVE HASH SELF-TEST FAILED: %08X%08X / %08X%08X, expected %08X%08X / %08X%08X",
                           h1, l1, h2, l2, NF_FNV_HI, NF_FNV_LO, NF_KAT_HI, NF_KAT_LO))
        stop_note("REFUSED", "native hash self-test failed -- nothing entered")
        return
    end
end
ulog(string.format("SHELL NATIVE HASH INSTALLED at slot+0x%X (%d bytes, w32fnv %08X%08X; self-test 2/2 PASS) -- the bundle check runs in native code",
                   NF_RX_OFF, NF_SIZE, NF_FNV_HI, NF_FNV_LO))
do
    local order = {}
    for _, img in ipairs(IMAGES) do order[#order + 1] = img end
    table.sort(order, function(a, b) return a.off < b.off end)
    local at = 0
    for _, img in ipairs(order) do
        if img.off ~= at then at = -1 break end
        at = at + img.len
    end
    if at ~= G1.BUNDLE_LEN then
        stop_note("REFUSED", "bundle slices do not cover the bundle exactly -- nothing entered")
        return
    end
end
local heap_before_check = lua_heap_kb()
for _, img in ipairs(IMAGES) do
    local hi, lo = native_fnv(SHELLCODE_SCRATCH + img.off, img.len)
    local ok = (hi == img.fnv_hi and lo == img.fnv_lo)
    ulog(string.format("SHELL BUNDLE slice %s [%d, %d) w32fnv %08X%08X, expected %08X%08X -> %s",
                       img.id, img.off, img.off + img.len, hi, lo, img.fnv_hi, img.fnv_lo, ok and "MATCH" or "MISMATCH"))
    if not ok then
        stop_note("REFUSED", "bundle slice " .. img.id .. " is not the built image -- nothing executed")
        return
    end
end
ulog(string.format("SHELL BUNDLE VERIFIED: %d slices cover [0, %d) exactly, native hash; lua heap %d KB (%+d KB for the check)",
                   #IMAGES, G1.BUNDLE_LEN, math.floor(lua_heap_kb()), math.floor(lua_heap_kb() - heap_before_check)))

-- ================================================== STAGE = COPY + GATE ==
-- Copy the image from the retained bundle into the slot through the RW
-- aliases, then verify what is actually executable. Entry is allowed only on
-- an exact match (u1f_shell.lua.in:301-326, without the pre-copy slice hash).
--
-- G5c (production): FULL byte-for-byte verification on EVERY stage via the
-- PRISTINE memcmp installed at init. ONE native call per stage:
--     verifier_fn(img.entry, img.src, img.len) == 0
-- returns true iff every one of img.len bytes at the RX slot equals the
-- corresponding byte of the retained bundle slice. Same gate as the full
-- w32fnv in g5b, with the per-byte loop in native code and zero per-call Lua
-- heap allocation. The verifier bytes live past the last byte any image
-- writes, so no stage can corrupt them.
local function stage(img)
    local plan = img.plan
    for i = 1, #plan do
        local p = plan[i]
        jit_memcpy(p.dst, p.src, p.len)
    end
    RUN.copies = RUN.copies + 1
    local mc = verifier_fn(img.entry, img.src, img.len)
    if mc ~= 0 then
        ulog(string.format("SHELL STAGE %s: copied %d bytes to slot+%s (copy #%d); pristine memcmp -> %d -- ENTRY REFUSED (RX bytes differ from retained bundle slice)",
                           img.id, img.len, hx(img.place), RUN.copies, mc))
        return false
    end
    ulog(string.format("SHELL STAGE %s: copied %d bytes to slot+%s (copy #%d); pristine memcmp rc 0 -> INTACT -- entry allowed",
                       img.id, img.len, hx(img.place), RUN.copies))
    return true
end

-- ===================================================== NATIVE ENTRIES ==
-- G5c: ONE timespec buffer for the whole session (Option C). The g5b version
-- did malloc(16) on every sleep -- four calls per cycle = 64 B/cycle of
-- tracked native storage. This buffer is zeroed and refilled in place.
local SLEEP_TS = malloc(16)
local function sleep_ms(ms)
    write64(SLEEP_TS, ms // 1000); write64(SLEEP_TS + 8, (ms % 1000) * 1000 * 1000)
    syscall.nanosleep(SLEEP_TS, 0)
end

-- userId for scePadGetHandle / savedata, resolved exactly as the guirev2
-- launcher does (m0.lua.in:261-273).
local uid_buf = malloc(4)
write32(uid_buf, 0)
pcall(function()
    if not sceKernelLoadStartModule then
        sceKernelLoadStartModule = func_wrap(
            dlsym(LIBKERNEL_HANDLE, "sceKernelLoadStartModule"))
    end
    local libUser   = sceKernelLoadStartModule(
        "libSceUserService.sprx", 0, 0, 0, 0, 0)
    local getUserId = dlsym(libUser, "sceUserServiceGetInitialUser")
    if getUserId then func_wrap(getUserId)(uid_buf) end
end)
local userId = read32(uid_buf)

-- Session video record at ext +0x70..+0x88: written in, read back.
local vid = { 0, 0, 0, 0 }

-- G5c: TWO ext buffers for the whole session -- one for the frontend, one for
-- the consumer. The g5b version did malloc(0x98) twice per cycle, 304 B of
-- tracked native storage per cycle. reset_ext() zeros and refills in place.
local EXT_FE = malloc(0x98)
local EXT_CO = malloc(0x98)
local function reset_ext(ext, blk_)
    for i = 0, 0x97 do write8(ext + i, 0) end
    for i = 1, 4 do write64(ext + 0x68 + 8 * i, vid[i]) end
    write64(ext + 0x00, 0xDEAD)
    write32(ext + 0x18, log_sock)
    write32(ext + 0x1C, -1)
    for i = 0, 15 do write8(ext + 0x20 + i, read8(log_sa + i)) end
    write64(ext + 0x30, blk_)
    write64(ext + 0x48, userId)
    return ext
end

local function native_call(addr, ext)
    if RUN.natives > 0 then
        sleep_ms(1500)
        RUN.settles = RUN.settles + 1
        ulog(string.format("SHELL: 1.5 s settle before native entry #%d", RUN.natives + 1))
    end
    RUN.natives = RUN.natives + 1
    func_wrap(addr)(EBOOT_BASE, SCE_KERNEL_DLSYM, ext)
    for i = 1, 4 do vid[i] = read64(ext + 0x68 + 8 * i) end
    flex("RETURNED")                     -- G5: the image's own last FLEX RETURN line should equal this
    -- SHELL-L1 (mkbundle --shell-l1) revision R1 (mkbundle_exp --shell-l1r): the 300 ms post-return margin is skipped
    -- ONLY when the consumer the shell itself just launched (RUN.l1_cons, set at the launch site) returned exactly ITS
    -- OWN clean exit (GBA -610, SNES -710, PS1 -910). Two consumers may share an entry address (GBA and PS1 are both at
    -- slot+0), so the address alone never names the consumer. A consumer image creates no thread, hands the audio port
    -- back flushed and releases its own arena before it returns. The frontend's returns and every other status keep the
    -- 300 ms exactly as before; the settle before the next native entry and the reclaim are unchanged.
    local l1_st, l1_c, l1_id = read64(ext + 0x00), RUN.l1_cons, nil
    if ext == EXT_CO and l1_c and addr == l1_c.entry and l1_st == l1_c.clean then l1_id = l1_c.id end
    if l1_id then
        ulog(string.format("SHELL L1: %s returned its clean exit %d -- post-return wait skipped (0 ms instead of 300 ms)", l1_id, l1_st))
    else
        sleep_ms(300)                        -- let the returned image's threads finish their last instructions
    end
end

-- BOOT-RW RECLAIM (u1f_shell.lua.in:424-449): release the returned image's
-- own span at slot+H once both fault traps are back at their defaults.
local function reclaim(img)
    local why
    if br_sig and br_um then
        local r1, r2
        for i = 0, 31 do write8(br_act + i, 0) end
        pcall(function() r1 = br_sig(11, br_act, 0) r2 = br_sig(10, br_act, 0) end)
        if r1 == 0 and r2 == 0 then
            local span = pgup(img.bss_end - img.data_start)
            local rc
            pcall(function() rc = br_um(slot_rx + G1.H, span) end)
            if rc == 0 then
                ulog(string.format("SHELL RECLAIM %s: trap restore rc 0/0; boot RW [slot+%s, slot+%s) munmap rc 0", img.id, hx(G1.H), hx(G1.H + span)))
                return true
            end
            why = "munmap rc " .. tostring(rc)
        else
            why = string.format("trap restore rc %s/%s -- boot RW kept", tostring(r1), tostring(r2))
        end
    else why = "sigaction/munmap unresolved" end
    ulog("SHELL RECLAIM " .. img.id .. " FAILED: " .. why)
    return false
end

-- ========================================================== LAUNCH BLOCK ==
-- native/include/luaport_launch.h (offsets are the contract).
local BLK = { SIZE = 0x400, MAGIC = 0x314C504C, TAIL = 0x5A4C504C, VERSION = 1,
              ACTION = 0x00C, SYSTEM = 0x010, SHELL_FLAGS = 0x028, RES_EXT = 0x02C, RES_SESSION = 0x030,
              RES_FRAMES = 0x034, RES_FLAGS = 0x038, LAUNCHES = 0x03C, PATH = 0x040, TAIL_OFF = 0x3FC }
local SF_RETURNED, SF_BLOCKED, SF_KILLAPP = 1, 2, 4
local FE_EXIT, FE_LAUNCH, FE_STUCK, FE_EXIT_HOME = 0, -840, -841, -845
-- FRONTEND_ACTIVE UI-03 (Exit to PS5 Home): the frontend can only OFFER it
-- when this environment provides a killApp function, and it only RETURNS
-- FE_EXIT_HOME after it has verified its own clean shutdown (loader + mixer
-- joined, audio port closed, direct memory released). The shell -- the
-- execution context that is still running at that point -- then calls
-- killApp exactly once, after its own summary. No killApp: never offered.
local KILLAPP_OK = type(killApp) == "function"

local blk = malloc(BLK.SIZE)
for i = 0, BLK.SIZE - 1 do write8(blk + i, 0) end
write32(blk + 0x000, BLK.MAGIC)
write32(blk + 0x004, BLK.VERSION)
write32(blk + 0x008, BLK.SIZE)
write32(blk + BLK.TAIL_OFF, BLK.TAIL)

-- G5 AUTO-CYCLE harness record (luaport_launch.h LPL_OFF_AUTO 0x2F0): written ONCE here,
-- never touched again by the shell. AUTO.cycles == 0 (the product bundle) leaves the
-- record zero and nothing below changes behaviour. With it on, the frontend drives the
-- launches through its own input path and the consumer returns after a frame budget; the
-- shell's loop is the same loop either way.
local AUTO_OFF, AUTO_MAGIC = 0x2F0, 0x31545541
if AUTO.cycles > 0 then
    write32(blk + AUTO_OFF + 0x0, AUTO_MAGIC)
    write32(blk + AUTO_OFF + 0x4, AUTO.cycles)
    write32(blk + AUTO_OFF + 0x8, AUTO.dwell_ms)
    write32(blk + AUTO_OFF + 0xC, AUTO.play_frames)
    ulog(string.format("SHELL AUTO: harness ON -- %d launch/return cycles, %d ms dwell per frontend entry, %d emulated frames per game; real pad input cancels it",
                       AUTO.cycles, AUTO.dwell_ms, AUTO.play_frames))
else
    ulog("SHELL AUTO: harness OFF (product shell)")
end

local function r32(off) return read32(blk + off) & 0xFFFFFFFF end
local function s32(off) local v = r32(off) if v >= 0x80000000 then v = v - 0x100000000 end return v end
local function blk_ok() return r32(0x000) == BLK.MAGIC and r32(BLK.TAIL_OFF) == BLK.TAIL end
local function cstr(off, cap)
    local t = {}
    for i = 0, cap - 1 do
        local c = read8(blk + off + i) & 0xFF
        if c == 0 then break end
        t[#t + 1] = string.char((c >= 32 and c < 127) and c or 63)
    end
    return table.concat(t)
end

-- ============================================================ THE SESSION ==
local returned = false               -- the previous native was a consumer
local blocked  = false               -- no further consumer launches this session
local launches = 0
local stop = nil
local exit_home = false
ulog("SHELL EXIT HOME: killApp " .. (KILLAPP_OK and "AVAILABLE -- the frontend may offer Exit to PS5 Home" or "not provided by this environment -- Exit to PS5 Home is not offered"))

while true do
    RUN.fe = RUN.fe + 1
    -- Phase 1: stage + enter the frontend. Scoped so `ext` and any format
    -- strings go out of scope before the return decode (Option A).
    local status, step
    do
        if not stage(G1.FE) then stop = "frontend RX readback mismatch -- not entered" break end
        flex("STAGED fe")
        flex_gc_experiment()

        write32(blk + BLK.SHELL_FLAGS, (returned and SF_RETURNED or 0) | (blocked and SF_BLOCKED or 0) | (KILLAPP_OK and SF_KILLAPP or 0))
        write32(blk + BLK.LAUNCHES, launches)
        write32(blk + BLK.ACTION, 0)
        reset_ext(EXT_FE, blk)
        ulog(string.format("SHELL FE #%d: entering the frontend at %s (slot+%s); flags returned %s blocked %s; launches so far %d",
                           RUN.fe, hx(G1.FE.entry), hx(G1.FE.place), tostring(returned), tostring(blocked), launches))
        flex_cycle(flex("NPRE fe"))
        native_call(G1.FE.entry, EXT_FE)
        flex("NPOST fe")
        returned = false

        status, step = read64(EXT_FE + 0x00), read64(EXT_FE + 0x08)
        ulog(string.format("SHELL FE #%d returned status=%d step=%d; block %s; action %d system %d",
                           RUN.fe, status, step, blk_ok() and "INTACT" or "CORRUPTED", r32(BLK.ACTION), r32(BLK.SYSTEM)))
    end

    if status == FE_EXIT then
        break                                             -- operator exit: the frontend finalized the display itself
    elseif status == FE_EXIT_HOME and KILLAPP_OK then
        exit_home = true
        break                                             -- clean shutdown verified by the frontend; killApp after the summary
    elseif status == FE_STUCK then
        stop = "the frontend could not stop a worker thread -- its memory is left in place; relaunch the host game" break
    elseif status ~= FE_LAUNCH then
        stop = string.format("frontend returned status %d (step %d) -- not re-entered", status, step) break
    end
    if not blk_ok() then stop = "launch block corrupted after the frontend returned -- request not trusted" break end
    if r32(BLK.ACTION) ~= 1 then stop = "frontend returned LAUNCH without a request in the block" break end

    -- The frontend confirmed its worker threads are gone before returning LAUNCH.
    if not reclaim(G1.FE) then stop = "frontend memory could not be reclaimed -- no consumer was started; relaunch the host game" break end
    flex("RECLAIMED fe")

    local sys = r32(BLK.SYSTEM)
    local c = G1.CONS[sys]
    -- RC (N64 frontend, 2026-11-28): the frontend's per-game graphics choice can ask for a consumer's alternate image. Only
    -- the PS1 has one: request flags VALID (0x100) with resolution code 1 (bits 9..11) = Enhanced 2x -> the PSX2X image.
    -- Every other request (and every other system) takes the consumer's own image exactly as before.
    if c and c.alt and G1.CONS[c.alt] then
        local rq = r32(0x2C0)
        if (rq & 0x100) ~= 0 and ((rq >> 9) & 7) == 1 then
            ulog(string.format("SHELL IMAGE: system %d request flags 0x%X ask for Enhanced 2x -> %s instead of %s", sys, rq, G1.CONS[c.alt].id, c.id))
            c = G1.CONS[c.alt]
        end
    end
    local path = cstr(BLK.PATH, 512)
    write32(blk + BLK.RES_SESSION, 0); write32(blk + BLK.RES_FRAMES, 0); write32(blk + BLK.RES_FLAGS, 0)
    if not c then
        ulog(string.format("SHELL LAUNCH REFUSED: no consumer image for system %d in this bundle", sys))
        write32(blk + BLK.RES_EXT, -842)                  -- signed write, as the proven `write32(ext + 0x1C, -1)`
    elseif blocked then
        ulog("SHELL LAUNCH REFUSED: launches are blocked for this session (an earlier consumer return was not clean)")
        write32(blk + BLK.RES_EXT, -843)
    elseif not stage(c) then
        ulog("SHELL LAUNCH REFUSED: " .. c.id .. " RX readback mismatch -- not entered; launches blocked for this session")
        write32(blk + BLK.RES_EXT, -844)
        blocked = true
    else
        -- Phase 2: consumer entry + return decode, scoped (Option A).
        do
            flex("STAGED " .. c.id)
            launches = launches + 1
            RUN.cons = RUN.cons + 1
            reset_ext(EXT_CO, blk)
            ulog(string.format("SHELL ENTER %s #%d: _start at %s (slot+%s); clean exit %d; request: %s",
                               c.id, launches, hx(c.entry), hx(c.place), c.clean, path))
            flex("NPRE " .. c.id)
            RUN.l1_cons = c                      -- SHELL-L1 R1: the consumer this entry is for, held by the shell itself
            native_call(c.entry, EXT_CO)
            RUN.l1_cons = nil
            flex("NPOST " .. c.id)
            local cs, cstep = read64(EXT_CO + 0x00), read64(EXT_CO + 0x08)
            local clean = (cs == c.clean)
            ulog(string.format("SHELL RETURN %s: status=%d step=%d -> %s; session result %d, %d game frame(s), flags 0x%X; block %s",
                               c.id, cs, cstep, clean and "CLEAN EXIT" or "NOT CLEAN",
                               s32(BLK.RES_SESSION), r32(BLK.RES_FRAMES), r32(BLK.RES_FLAGS), blk_ok() and "INTACT" or "CORRUPTED"))
            if not blk_ok() then stop = "launch block corrupted after the consumer returned" break end
            write32(blk + BLK.RES_EXT, clean and 0 or cs)     -- 0 = clean; otherwise the consumer's own (negative) status
            if not clean then
                blocked = true
                ulog(string.format("SHELL CONTAINED: %s exit %d is not its clean exit %d -- no further launches this session", c.id, cs, c.clean))
            end
            if cs == -640 then
                -- the consumer refused before it mapped anything of its own beyond the boot RW region
                ulog("SHELL: " .. c.id .. " reported NO VALID LAUNCH REQUEST")
            end
            if not reclaim(c) then
                blocked = true
                ulog("SHELL CONTAINED: " .. c.id .. " memory could not be reclaimed -- no further launches this session")
            end
            flex("RECLAIMED " .. c.id)
        end
    end
    returned = true
end

flex("EXIT")
if AUTO.cycles > 0 then
    local done, fl, mem_stop = r32(AUTO_OFF + 0x10), r32(AUTO_OFF + 0x14), r32(AUTO_OFF + 0x18)
    local why
    if (fl & 0x08) ~= 0 then why = string.format("STOPPED: LOW MEMORY (%d B left, floor %d B)", mem_stop, 16 << 20)
    elseif (fl & 0x10) ~= 0 then why = string.format("STOPPED: DEGRADING (%d B at the stopping entry; one cycle lost more than %d B)", mem_stop, 6 << 20)
    elseif (fl & 0x20) ~= 0 then why = "STOPPED: LIFECYCLE (a launch did not end cleanly / silent / blocked)"
    elseif (fl & 0x01) ~= 0 then why = "CANCELLED by real pad input"
    elseif (fl & 0x02) ~= 0 then why = "NO GAMES on the GBA page"
    elseif (fl & 0x04) ~= 0 then why = "FINISHED: all requested launches done"
    else why = "ended without a harness verdict (frontend did not reach its exit decision)" end
    ulog(string.format("SHELL AUTO RESULT: %d of %d launches requested by the harness, %d completed by the shell; flags 0x%X -- %s",
                       done, AUTO.cycles, launches, fl, why))
end
ulog(string.format("SHELL SUMMARY: frontend entries %d, consumer entries %d, native entries %d, image copies %d, launches %d, blocked %s",
                   RUN.fe, RUN.cons, RUN.natives, RUN.copies, launches, tostring(blocked)))
if stop then
    stop_note("STOPPED", stop)
elseif exit_home then
    stop_note("EXIT TO PS5 HOME", string.format("frontend entries %d, games launched %d", RUN.fe, launches))
else
    stop_note("EXIT BY OPERATOR", string.format("frontend entries %d, games launched %d", RUN.fe, launches))
end
if exit_home and not stop then
    -- exactly once, from this still-running context, after everything above
    ulog("SHELL EXIT HOME: calling killApp (once)")
    local ok, err = pcall(killApp)
    ulog("SHELL EXIT HOME: killApp returned ok=" .. tostring(ok) .. " " .. tostring(err) .. " -- the host application is still running")
end
