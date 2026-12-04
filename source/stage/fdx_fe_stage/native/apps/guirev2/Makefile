# GUI REV2 standalone Makefile.
#
# Builds a new native app — does NOT touch the frozen runtime layer tree,
# does NOT regenerate any frozen output. Outputs land in
# ../../build/guirev2/ relative to this directory.
#
# Compile: WSL / Linux gcc 15.2.0 (verified present on the dev PC).
#
#   make            compile, link, size report
#   make clean      delete the build/ output only
#   make verify     static offline checks (nm, readelf)
#
# No `send` target — hardware transmission is NOT authorized this stage.

CC      ?= gcc
OBJCOPY ?= objcopy
READELF ?= readelf
NM      ?= nm

# Allow overriding via `make RT=...` for operator reference builds.
RT      ?= ../../../../LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer

TARGET  := guirev2
# FRONTEND_ACTIVE: BUILD is overridable so UI-polish candidates never
# overwrite the R3 outputs in build/guirev2 (tools/build_frontend_active.sh).
BUILD   ?= ../../../build/guirev2
# FRONTEND_ACTIVE: extra include dirs (the build script passes an include
# shim so the sources' literal "../../../../LUAp0rtRuntimePOC/..." includes
# resolve from this relocated workspace; the runtime itself is read-only).
EXTRA_INC ?=
# FRONTEND_ACTIVE UI polish: build tag printed in the BUILD banner.
UI_BUILD_TAG ?= FRONTEND_ACTIVE_DEV

# Match the frozen Makefile's compile flags exactly so the new object is
# link-compatible with the frozen runtime objects.
BASEFLAGS = -Os -ffreestanding -fno-stack-protector -fno-builtin \
            -fpie -mno-red-zone -fomit-frame-pointer -fcf-protection=none \
            -fno-exceptions -fno-unwind-tables -fno-asynchronous-unwind-tables \
            -fno-strict-aliasing -fvisibility=hidden

INCLUDES = -I$(RT)/runtime -I$(RT)/runtime/libc -I../../include $(EXTRA_INC)

USB_ROM_MOUNT ?= 0
# USB_SAVES_STAGE1: optional disposable self-test gate. Default 0 keeps the
# build byte-identical to USB_STAGE3_WRITEPROBE launch behavior; set to 1
# only for a bounded hardware fixture that writes under /luaport_usb/saves/
# _selftest/ exclusively.
SAVES_SELFTEST ?= 0
# USB_SAVES_STAGE3_RECOVERY: optional disposable interrupted-save recovery
# self-test. Default 0 keeps the build free of recovery-selftest code; set
# to 1 to exercise the universal recovery pipeline under
# /luaport_usb/saves/_selftest/ against the four documented interrupted-
# commit states. Independent of SAVES_SELFTEST; both may be on at once.
SAVES_RECOVERY_SELFTEST ?= 0
# GBA_SAVE_INVENTORY (universal save integration PHASE 1): optional
# read-only enumeration of /savedata0/gba/*.sav + *.hdr and the USB
# mirror under /luaport_usb/saves/gba/. Default 0 keeps the probe out.
# Writes NOTHING anywhere; see native/apps/guirev2/gba_save_inventory.h
# for the safety contract. Requires USB_ROM_MOUNT=1 (the mount guard in
# main.c refuses the build otherwise).
GBA_SAVE_INVENTORY ?= 0
# GBA_SAVE_MIRROR_SELFTEST (universal save integration PHASE 2): optional
# disposable pair-aware (battery.sav + battery.hdr) write/read/recover
# selftest under /luaport_usb/saves/_mirror_selftest/. Default 0 keeps
# the probe out. Requires USB_ROM_MOUNT=1 (the mount guard in main.c
# refuses the build otherwise). NEVER touches real GBA saves.
GBA_SAVE_MIRROR_SELFTEST ?= 0
# GBA_SAVE_SESSION_SELFTEST (universal save integration PHASE 3A): optional
# in-memory post-session trigger classifier selftest. Pure RAM diff; no
# file I/O; no USB mount needed. Default 0 keeps the probe out.
GBA_SAVE_SESSION_SELFTEST ?= 0
# GBA_SAVE_SESSION_LIVE (universal save integration PHASE 3B0): real-session
# observer. Wires an arm hook before LPL_ACT_LAUNCH + an observe hook on
# LPL_SF_RETURNED, and prints a GBA SAVE SESSION LIVE banner on the return
# frame. Pure RAM module; the only external data is the launch block's
# own ctx[3] word (frontend-owned) + the Phase-1 inventory this frontend
# already runs. Does NOT write real GBA saves; does NOT modify /savedata0;
# does NOT activate USB save redirection. Default 0.
GBA_SAVE_SESSION_LIVE ?= 0
# GBA_SAVE_SESSION_PERSIST (universal save integration PHASE 3B1): adds
# per-game save-session tracking via a bounded side-file at
# /luaport_usb/saves/_sessobs/0000000000000000/current.bin, written +
# read through the universal save_storage reserved-label pipeline. The
# observer matches BEFORE/AFTER entries by stable universal_id (not
# directory enumeration order) and names the specific cartridge whose
# save state changed when identity is unambiguous. Requires
# GBA_SAVE_SESSION_LIVE=1 (reuses ctx[3] sentinel) + GBA_SAVE_INVENTORY=1
# (reuses Phase-1 rows). Writes NO real GBA saves; writes NO
# /luaport_usb/saves/gba/* paths. Default 0.
GBA_SAVE_SESSION_PERSIST ?= 0
# GBA_SAVE_MIRROR_ELIGIBILITY (universal USB save-mirror integration
# PHASE 3C0): adds a read-only eligibility gate that evaluates whether a
# just-observed session's single changed save pair would qualify for a
# future protected USB mirror. The gate NEVER writes a real save byte;
# it only reports verdict/reason over UDP. Requires GBA_SAVE_SESSION_PERSIST=1
# (consumes Phase 3B1 PERSIST OBSERVE + Phase 3B0 LIVE + Phase 1
# inventory records). Default 0.
GBA_SAVE_MIRROR_ELIGIBILITY ?= 0
# GBA_SAVE_PAIR_SELFTEST (PHASE 3C2): disposable universal save-pair
# publication + 13-scenario selftest under
# /luaport_usb/saves/_mirror_selftest/<nonce>/. Writes synthetic data
# only; NEVER touches /savedata0/gba/* or /luaport_usb/saves/gba/*.
# Reuses the ALREADY-HW-QUALIFIED save_storage reserved-label pipeline;
# no parallel storage. Default 0.
GBA_SAVE_PAIR_SELFTEST ?= 0
# GBA_SAVE_MIRROR_ROM_FNV_PROBE (universal USB save-mirror integration
# PHASE 3D0.5): adds a READ-ONLY, diagnostic-only frontend ROM-FNV
# probe armed at every GBA launch and reported as a three-way compare
# at every clean return. The probe NEVER writes, renames, unlinks or
# mounts anything; mirror_write_enabled remains hard-coded 0. Requires
# GBA_SAVE_MIRROR_ELIGIBILITY=1 (consumes expected/observed rom_fnv).
# Default 0.
GBA_SAVE_MIRROR_ROM_FNV_PROBE ?= 0
# SPACE_R1 (2026-11-22): STRIP_INACTIVE_SELFTESTS=1 leaves OUT of the image the five self-test functions whose only
# call sites in main.c are compiled out by their own flags (USB_SAVES_SELFTEST, USB_SAVES_RECOVERY_SELFTEST,
# GBA_SAVE_MIRROR_SELFTEST, GBA_SAVE_SESSION_SELFTEST, GBA_SAVE_PAIR_SELFTEST all 0): they are linked today but can
# never run. The source files are compiled exactly as before; only those five bodies are placed in the section
# .luaport_r1_strip, which R1_STRIP_STEP removes from the object before the link, so every other function is
# generated identically. A self-test whose own flag is 1 is never tagged, so every diagnostic build keeps it, and the
# hosted harnesses (which pass no GUIREV2_* flag) compile all of them. Default 0: every earlier build is unchanged.
STRIP_INACTIVE_SELFTESTS ?= 0
OBJDUMP ?= objdump
ifeq ($(STRIP_INACTIVE_SELFTESTS),1)
R1_STRIP_STEP = if $(OBJDUMP) -h $@ | grep -q ' \.luaport_r1_strip '; then $(OBJCOPY) --remove-section=.luaport_r1_strip --remove-section=.rela.luaport_r1_strip $@; fi
else
R1_STRIP_STEP = true
endif
# SPACE_R2 (2026-11-23): SPACE_R2=1 (requires STRIP_INACTIVE_SELFTESTS=1) also leaves OUT every function marked
# LP_R2_STRIP (space_r2.h): app code with no reference from live code or data in the production image. Same method
# as SPACE_R1: the marked bodies go to .luaport_r2_strip, removed from each object before the link. It also
# compiles the frontend's copies of three frozen runtime objects (gfx.o shim.o savedata.o; their sources are read,
# never changed) with -ffunction-sections and removes the listed unreferenced functions (each listed section must
# exist). memcmp (the launch shell's pristine verifier, required by mkbundle.py), every mem*/str* helper and abs
# are kept. main.c is not affected. Default 0: every earlier build compiles with the same command and is unchanged.
SPACE_R2 ?= 0
ifeq ($(SPACE_R2),1)
ifneq ($(STRIP_INACTIVE_SELFTESTS),1)
$(error SPACE_R2=1 requires STRIP_INACTIVE_SELFTESTS=1)
endif
R2_STRIP_STEP = if $(OBJDUMP) -h $@ | grep -q ' \.luaport_r2_strip '; then $(OBJCOPY) --remove-section=.luaport_r2_strip --remove-section=.rela.luaport_r2_strip $@; fi
R2_RT_CFLAGS = -ffunction-sections
R2_RT_DROP_shim.o = fopen fclose fread fwrite fseek fseeko ftell ftello fgetc fgets fputc fputs fprintf fflush fileno fstat stat rewind puts sprintf vsnprintf gmtime localtime time raw_write wbuf_flush malloc calloc realloc free arena_reset arena_used
R2_RT_DROP_savedata.o = plat_savedata_begin_write plat_savedata_end_write plat_savedata_init plat_savedata_is_ready plat_savedata_mkdir sd_copy_str.constprop.0 sd_mount_any sd_mount_dir
R2_RT_DROP_gfx.o = blit_ui clear_fb draw_border draw_centered draw_char draw_hline draw_str fill_rect str_len ui_fill
R2_RT_STEP = for f in $(R2_RT_DROP_$(@F)); do $(OBJDUMP) -h $@ | grep -qF " .text.$$f " || { echo "SPACE_R2: section .text.$$f not in $@"; exit 1; }; done; $(OBJCOPY) $(foreach f,$(R2_RT_DROP_$(@F)),--remove-section=.text.$(f) --remove-section=.rela.text.$(f)) $@
else
R2_STRIP_STEP = true
R2_RT_CFLAGS =
R2_RT_STEP = true
endif
# U1 MIRROR_CORE BEGIN
# U1 (2026-11-23): MIRROR_CORE=1 links the universal two-slot save-mirror core (save_mirror_core.c), its
# operator policy (save_mirror_policy.c) and the GBA adapter (gba_save_mirror_adapter.c) INSTEAD of the
# R3 writer, ack, origin preflight and cartridge gate. Requires SPACE_R2=1 and REAL_MIRROR_WRITER=0.
# Default 0: every earlier build compiles with the same commands and is unchanged.
MIRROR_CORE ?= 0
ifeq ($(MIRROR_CORE),1)
ifneq ($(SPACE_R2),1)
$(error MIRROR_CORE=1 requires SPACE_R2=1)
endif
ifneq ($(REAL_MIRROR_WRITER),0)
$(error MIRROR_CORE=1 replaces the R3 writer: set REAL_MIRROR_WRITER=0)
endif
endif
# U1 MIRROR_CORE END
# S1 MIRROR_SNES BEGIN
# S1 (2026-11-25): MIRROR_SNES=1 adds the SNES adapter of the universal save service (snes_save_mirror_adapter.c):
# SNES launches arm the universal observer with SNES rows, SNES returns mirror through the SAME core, manifests and
# policy. Requires MIRROR_CORE=1. Default 0: every earlier build compiles with the same commands and is unchanged.
MIRROR_SNES ?= 0
ifeq ($(MIRROR_SNES),1)
ifneq ($(MIRROR_CORE),1)
$(error MIRROR_SNES=1 requires MIRROR_CORE=1)
endif
endif
# S1T1 ARM TIMING BEGIN
# S1T1 (2026-11-25): S1_ARM_TIMING=1 adds the per-phase SNES arm timing record and a warm second read-only inventory
# pass at the SNES launch (DIAGNOSTIC; no save, side-file or decision changes). Requires MIRROR_SNES=1. Default 0:
# FRONTEND_MIRROR_S1 and every earlier build compile with the same commands and are byte-identical.
S1_ARM_TIMING ?= 0
ifeq ($(S1_ARM_TIMING),1)
ifneq ($(MIRROR_SNES),1)
$(error S1_ARM_TIMING=1 requires MIRROR_SNES=1)
endif
endif
# S1T1 ARM TIMING END
# S1 MIRROR_SNES END
# USB1 MIRROR_PS1 BEGIN
# USB1 (2026-11-27, EXPERIMENTAL): MIRROR_PS1=1 adds the PS1 adapter of the universal save service
# (psx_save_mirror_adapter.c): after a clean PS1 return the /savedata0/psx master cards go through the SAME core,
# manifests and operator policy (systems bit 2). Requires MIRROR_CORE=1 and PS1_FRONTEND=1. Default 0: every
# earlier build compiles with the same commands and is unchanged.
MIRROR_PS1 ?= 0
ifeq ($(MIRROR_PS1),1)
ifneq ($(MIRROR_CORE),1)
$(error MIRROR_PS1=1 requires MIRROR_CORE=1)
endif
ifneq ($(PS1_FRONTEND),1)
$(error MIRROR_PS1=1 requires PS1_FRONTEND=1)
endif
endif
# USB1 MIRROR_PS1 END
# S1P1 SWITCHES BEGIN
# S1P1 (2026-11-25), each change independently switchable (default 0: every earlier build is byte-identical):
#   S1_FE_INVENTORY=1  change 1 -- the SNES launch-time fingerprints are taken at frontend entry (cached in
#                      g_snes_rows) instead of in the Play frame; the Play arm falls back to its own inventory when
#                      the cache is invalid. Requires MIRROR_SNES=1.
#   LOADBAR=1          change 2 -- the shared straight loading bar (native/include/luaport_loadbar.h) replaces the
#                      splash's wavy neon line, its beam and the tracer hand-off (consumers then hold the frontend's
#                      last frame, the G3a path).
S1_FE_INVENTORY ?= 0
LOADBAR ?= 0
ifeq ($(S1_FE_INVENTORY),1)
ifneq ($(MIRROR_SNES),1)
$(error S1_FE_INVENTORY=1 requires MIRROR_SNES=1)
endif
endif
# S1P1 SWITCHES END
# UX1 SWITCH BEGIN
# UX1 (2026-11-25), default 0: every earlier build is byte-identical.
#   RESUME_ANY=1       after a game, the frontend reopens the library page of WHICHEVER system launched it, on the game
#                      that was played (found by its file name; the recorded index is a hint). Before, only GBA did;
#                      every other system came back to the dashboard. Pure logic in ui_logic.c (ui_resume_*).
RESUME_ANY ?= 0
# UX1 SWITCH END
# UX2 SWITCH BEGIN
# UX2 (2026-11-25), default 0: every earlier build is byte-identical.
#   UX2_LOADING_IDENTITY=1  the loading splash shows the launched game's title and its system (launch_fx.c step 4,
#                      fitted by ui_load_title_fit in ui_logic.c) where it said "Starting game...". The title is the
#                      launch block's (the library's own); the system name and accent are its consumer row's.
#                      Wordmark, dots, loading bar and background are not touched. Requires LOADBAR=1.
UX2_LOADING_IDENTITY ?= 0
ifeq ($(UX2_LOADING_IDENTITY),1)
ifneq ($(LOADBAR),1)
$(error UX2_LOADING_IDENTITY=1 requires LOADBAR=1)
endif
endif
# UX2 SWITCH END
# PS1 FRONTEND SWITCH BEGIN
# PS1_FRONTEND (2026-11-26, EXPERIMENTAL), default 0: every earlier build is byte-identical.
#   PS1_FRONTEND=1     the PlayStation tile is installed, its library is read from roms/psx (.cue, .pbp) and Play
#                      launches system 2. Only for a bundle that carries the PS1 consumer image (the launch shell
#                      refuses a system it has no image for with -842).
PS1_FRONTEND ?= 0
# PS1 FRONTEND SWITCH END
# Phase 3D1 REAL-MIRROR WRITER (operator directive 2026-11-17):
# default 0 - writer + preflight + ack are NOT linked into the frontend.
# When =1: save_pair_mirror_write.c + save_pair_origin_preflight.c +
# save_pair_ack.c are added to APP_SRCS and -DGUIREV2_REAL_MIRROR_WRITER
# _IMPL=1 is passed so main.c compiles the writer invocation block.
# ACTIVATION OF REAL MIRRORING STILL REQUIRES two additional flags:
#   REAL_MIRROR_WRITER_AUTHORITY=1
#   REAL_MIRROR_WRITER_OPERATOR_ACK=1
# and a non-empty REAL_MIRROR_WRITER_EXPECTED_ACK_TOKEN. The compile-time
# #error in save_pair_writer_authority.h enforces the three-way requirement.
# Even then, the writer refuses at runtime unless the operator has written
# the single-use ack side-file for the exact approved cartridge.
REAL_MIRROR_WRITER ?= 0
REAL_MIRROR_WRITER_AUTHORITY ?= 0
REAL_MIRROR_WRITER_OPERATOR_ACK ?= 0
REAL_MIRROR_WRITER_EXPECTED_ACK_TOKEN ?=
# Phase 3D1 FIX2 (2026-11-17): operator-approved generation id for the
# writer context. Empty default; AUTHORITY=1 requires a nonzero 16-hex
# value (compile-time #error in save_pair_writer_authority.h). Pass the
# bare hex, e.g. REAL_MIRROR_WRITER_GENERATION_ID=0x380ab10442e6e323;
# the Makefile appends the ULL suffix.
REAL_MIRROR_WRITER_GENERATION_ID ?=
SRCFLAGS = $(BASEFLAGS) $(INCLUDES) -Wall -Wno-unused-function \
           -DGUIREV2_USB_MOUNT_ENABLE=$(USB_ROM_MOUNT) \
           -DGUIREV2_USB_SAVES_SELFTEST=$(SAVES_SELFTEST) \
           -DGUIREV2_USB_SAVES_RECOVERY_SELFTEST=$(SAVES_RECOVERY_SELFTEST) \
           -DGUIREV2_GBA_SAVE_INVENTORY=$(GBA_SAVE_INVENTORY) \
           -DGUIREV2_GBA_SAVE_MIRROR_SELFTEST=$(GBA_SAVE_MIRROR_SELFTEST) \
           -DGUIREV2_GBA_SAVE_SESSION_SELFTEST=$(GBA_SAVE_SESSION_SELFTEST) \
           -DGUIREV2_GBA_SAVE_SESSION_LIVE=$(GBA_SAVE_SESSION_LIVE) \
           -DGUIREV2_GBA_SAVE_SESSION_PERSIST=$(GBA_SAVE_SESSION_PERSIST) \
           -DGUIREV2_GBA_SAVE_MIRROR_ELIGIBILITY=$(GBA_SAVE_MIRROR_ELIGIBILITY) \
           -DGUIREV2_GBA_SAVE_PAIR_SELFTEST=$(GBA_SAVE_PAIR_SELFTEST) \
           -DGUIREV2_GBA_SAVE_MIRROR_ROM_FNV_PROBE=$(GBA_SAVE_MIRROR_ROM_FNV_PROBE) \
           -DGUIREV2_STRIP_INACTIVE_SELFTESTS=$(STRIP_INACTIVE_SELFTESTS) \
           -DGUIREV2_REAL_MIRROR_WRITER_IMPL=$(REAL_MIRROR_WRITER) \
           -DGUIREV2_REAL_MIRROR_WRITER_AUTHORITY=$(REAL_MIRROR_WRITER_AUTHORITY) \
           -DGUIREV2_REAL_MIRROR_WRITER_OPERATOR_ACK=$(REAL_MIRROR_WRITER_OPERATOR_ACK) \
           -DGUIREV2_UI_BUILD_TAG='"$(UI_BUILD_TAG)"'
ifeq ($(SPACE_R2),1)
SRCFLAGS += -DGUIREV2_SPACE_R2=1
endif
# U1 MIRROR_CORE BEGIN
ifeq ($(MIRROR_CORE),1)
SRCFLAGS += -DGUIREV2_MIRROR_CORE=1
endif
# U1 MIRROR_CORE END
# S1 MIRROR_SNES BEGIN
ifeq ($(MIRROR_SNES),1)
SRCFLAGS += -DGUIREV2_MIRROR_SNES=1
endif
# S1T1 ARM TIMING BEGIN
ifeq ($(S1_ARM_TIMING),1)
SRCFLAGS += -DGUIREV2_S1_ARM_TIMING=1 -DLPSNA_TIMING=1
endif
# S1T1 ARM TIMING END
# S1P1 SWITCHES BEGIN
ifeq ($(S1_FE_INVENTORY),1)
SRCFLAGS += -DGUIREV2_S1_FE_INVENTORY=1
endif
ifeq ($(LOADBAR),1)
SRCFLAGS += -DGUIREV2_LOADBAR=1
endif
# S1P1 SWITCHES END
# UX1 SWITCH BEGIN
ifeq ($(RESUME_ANY),1)
SRCFLAGS += -DGUIREV2_RESUME_ANY=1
endif
# UX1 SWITCH END
# UX2 SWITCH BEGIN
ifeq ($(UX2_LOADING_IDENTITY),1)
SRCFLAGS += -DGUIREV2_UX2_LOADING_IDENTITY=1
endif
# UX2 SWITCH END
# PS1 FRONTEND SWITCH BEGIN
ifeq ($(PS1_FRONTEND),1)
SRCFLAGS += -DGUIREV2_PS1_FRONTEND=1
endif
# PS1 FRONTEND SWITCH END
# USB1 MIRROR_PS1 BEGIN
ifeq ($(MIRROR_PS1),1)
SRCFLAGS += -DGUIREV2_MIRROR_PS1=1
endif
# USB1 MIRROR_PS1 END
# S1 MIRROR_SNES END
ifneq ($(strip $(REAL_MIRROR_WRITER_EXPECTED_ACK_TOKEN)),)
SRCFLAGS += -DGUIREV2_REAL_MIRROR_WRITER_EXPECTED_ACK_TOKEN='"$(REAL_MIRROR_WRITER_EXPECTED_ACK_TOKEN)"'
endif
ifneq ($(strip $(REAL_MIRROR_WRITER_GENERATION_ID)),)
SRCFLAGS += -DGUIREV2_REAL_MIRROR_WRITER_GENERATION_ID=$(REAL_MIRROR_WRITER_GENERATION_ID)ULL
endif
# R3W MF1 (2026-11-22): the ONE approved cartridge of a writer-enabled build (save_pair_mirror_gate.h). Empty by
# default; an AUTHORITY=1 build without all three does not compile. Empty values add nothing to the compile command,
# so every writer-disabled build is unchanged.
REAL_MIRROR_WRITER_APPROVED_UNIVERSAL_ID ?=
REAL_MIRROR_WRITER_APPROVED_NATIVE_ID ?=
REAL_MIRROR_WRITER_APPROVED_ROM_FNV ?=
ifneq ($(strip $(REAL_MIRROR_WRITER_APPROVED_UNIVERSAL_ID)),)
SRCFLAGS += -DGUIREV2_REAL_MIRROR_WRITER_APPROVED_UNIVERSAL_ID='"$(REAL_MIRROR_WRITER_APPROVED_UNIVERSAL_ID)"'
endif
ifneq ($(strip $(REAL_MIRROR_WRITER_APPROVED_NATIVE_ID)),)
SRCFLAGS += -DGUIREV2_REAL_MIRROR_WRITER_APPROVED_NATIVE_ID='"$(REAL_MIRROR_WRITER_APPROVED_NATIVE_ID)"'
endif
ifneq ($(strip $(REAL_MIRROR_WRITER_APPROVED_ROM_FNV)),)
SRCFLAGS += -DGUIREV2_REAL_MIRROR_WRITER_APPROVED_ROM_FNV=$(REAL_MIRROR_WRITER_APPROVED_ROM_FNV)u
endif

LDFLAGS  = -T $(RT)/runtime/linker.ld -nostdlib -nostartfiles -static-pie \
           -Wl,--build-id=none -Wl,-z,norelro -Wl,-Map=$(BUILD)/$(TARGET).map

# OWN sources (no modification to frozen tree).
# G5: audio_mix.c comes from the controlled copy ../../runtime_patch/audio_mix.c
# (adds amix_join); the protected apps/guirev2/audio_mix.c is not modified and
# no longer compiled here. Its object keeps the name audio_mix.o.
APP_SRCS  = main.c usbmount.c rom_storage.c save_storage.c gba_save_inventory.c gba_save_session.c gba_save_session_live.c save_session_persist.c gba_save_session_persist.c save_mirror_eligibility.c gba_save_mirror_eligibility.c save_pair_publish.c rom_fnv_probe.c gba_rom_fnv_probe.c rom_fnv_probe_persist.c font_atlas.c library.c assets.c anim.c fog.c dmem.c art_cache.c flow3d.c spine.c launch_fx.c ui_logic.c fx_simd.c
# Phase 3D1 writer + preflight + ack live in the source tree. In default
# builds (REAL_MIRROR_WRITER=0) they are NOT linked into the frontend;
# the FIX2C-C d0ae4e03 bundle stays byte-identical. A REAL_MIRROR_WRITER
# =1 build adds all three TUs to APP_SRCS so the main.c writer
# invocation block has symbols to resolve. The compile-time #error in
# save_pair_writer_authority.h still blocks a real-mirror-enabled build
# without AUTHORITY=1 AND OPERATOR_ACK=1 AND a provisioned ack side-
# file for the exact approved cartridge.
ifeq ($(REAL_MIRROR_WRITER),1)
APP_SRCS += save_pair_origin_preflight.c save_pair_mirror_write.c save_pair_ack.c
endif
# R3W MF1: the approved-identity + destination gate is linked ONLY when the writer's authority is on.
ifeq ($(REAL_MIRROR_WRITER_AUTHORITY),1)
APP_SRCS += save_pair_mirror_gate.c
endif
# U1 MIRROR_CORE BEGIN
ifeq ($(MIRROR_CORE),1)
APP_SRCS += save_mirror_core.c save_mirror_policy.c gba_save_mirror_adapter.c
endif
# U1 MIRROR_CORE END
# S1 MIRROR_SNES BEGIN
ifeq ($(MIRROR_SNES),1)
APP_SRCS += snes_save_mirror_adapter.c
endif
# S1 MIRROR_SNES END
# USB1 MIRROR_PS1 BEGIN
ifeq ($(MIRROR_PS1),1)
APP_SRCS += psx_save_mirror_adapter.c
endif
# USB1 MIRROR_PS1 END
# N64FE BACKEND BEGIN N64 frontend switch
# N64 FRONTEND (Claude + Fable, 2026-11-28), default 0: every earlier build is byte-identical.
#   N64_FRONTEND=1  the Nintendo 64 consumer (index 3), its library (roms/n64: .z64 .n64 .v64), Play, per-game graphics
#                   settings (N64 and PS1), Fable's UI (picker scrolling, graphics row) and, with MIRROR_CORE=1, the N64
#                   adapter of the universal save service (systems bit 3). Requires PS1_FRONTEND=1.
N64_FRONTEND ?= 0
ifeq ($(N64_FRONTEND),1)
ifneq ($(PS1_FRONTEND),1)
$(error N64_FRONTEND=1 requires PS1_FRONTEND=1)
endif
SRCFLAGS += -DGUIREV2_N64_FRONTEND=1
APP_SRCS += fe_gfx_settings.c fe_picker_scroll.c fe_gfx_ui.c
ifeq ($(MIRROR_CORE),1)
APP_SRCS += n64_save_mirror_adapter.c
endif
endif
# N64FE BACKEND END
# PRC1 G1 BEGIN GBA first-save USB backup switch
# G1_GBA_FIRST_SAVE=1 (default 0: byte-identical to RC1): arm the GBA observer when /savedata0/gba does not exist yet, and
# back up a game's first save (observer class NEW) through the same gates and two-slot core as an update.
G1_GBA_FIRST_SAVE ?= 0
ifeq ($(G1_GBA_FIRST_SAVE),1)
SRCFLAGS += -DGUIREV2_G1_GBA_FIRST_SAVE=1
endif
# PRC1 G1 END
# PRC1 G2 BEGIN SNES Integer Scaling switch
# G2_SNES_GFX=1 (default 0): the SNES row offers Integer Scaling (On = FILL 5x, Off = the ZOOM1 WIDE 6x5 picture), per game.
G2_SNES_GFX ?= 0
ifeq ($(G2_SNES_GFX),1)
SRCFLAGS += -DGUIREV2_G2_SNES_GFX=1
endif
# PRC1 G2 END
# V1_C4 BEGIN (S4) first-copy USB backup switch
# V1C4_S4=1 (default 0: byte-identical): after a clean GBA or SNES return, the first USB copy of the save the consumer
# handed over at launch-block offset 0x340 (save_first_copy.c). Requires MIRROR_CORE=1, MIRROR_SNES=1, N64_FRONTEND=1.
V1C4_S4 ?= 0
ifeq ($(V1C4_S4),1)
SRCFLAGS += -DGUIREV2_V1C4_S4=1
APP_SRCS += save_first_copy.c
endif
# V1_C4 END
AMIX_SRC  = ../../runtime_patch/audio_mix.c
PRIM_SRCS = ../../src/gui_easing.c ../../src/gui_draw.c

# Runtime sources we LINK against (compile them fresh, do NOT touch the
# frozen build outputs).
# G4: audio.c comes from the ONE controlled copy shared with the GBA direct
# build (../../runtime_patch/audio.c); the reference runtime/audio.c is not
# modified and no longer linked here.
AUDIO_SRC = ../../runtime_patch/audio.c
RT_SRCS   = $(RT)/runtime/platform.c \
            $(RT)/runtime/gfx.c \
            $(RT)/runtime/shim.c \
            $(RT)/runtime/savedata.c \
            $(AUDIO_SRC)

APP_OBJS  = $(patsubst %.c,$(BUILD)/%.o,$(notdir $(APP_SRCS))) $(BUILD)/audio_mix.o
PRIM_OBJS = $(BUILD)/gui_easing.o $(BUILD)/gui_draw.o
RT_OBJS   = $(BUILD)/platform.o $(BUILD)/gfx.o $(BUILD)/shim.o $(BUILD)/savedata.o $(BUILD)/audio.o
OBJS      = $(APP_OBJS) $(PRIM_OBJS) $(RT_OBJS)

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: %.c | $(BUILD)
	$(CC) $(SRCFLAGS) -c $< -o $@
	@$(R1_STRIP_STEP)
	@$(R2_STRIP_STEP)

$(BUILD)/gui_easing.o: ../../src/gui_easing.c | $(BUILD)
	$(CC) $(SRCFLAGS) -c $< -o $@

$(BUILD)/gui_draw.o: ../../src/gui_draw.c | $(BUILD)
	$(CC) $(SRCFLAGS) -c $< -o $@

$(BUILD)/platform.o: $(RT)/runtime/platform.c | $(BUILD)
	$(CC) $(SRCFLAGS) -c $< -o $@

$(BUILD)/gfx.o: $(RT)/runtime/gfx.c | $(BUILD)
	$(CC) $(SRCFLAGS) $(R2_RT_CFLAGS) -c $< -o $@
	@$(R2_RT_STEP)

$(BUILD)/shim.o: $(RT)/runtime/shim.c | $(BUILD)
	$(CC) $(SRCFLAGS) $(R2_RT_CFLAGS) -c $< -o $@
	@$(R2_RT_STEP)

$(BUILD)/savedata.o: $(RT)/runtime/savedata.c | $(BUILD)
	$(CC) $(SRCFLAGS) $(R2_RT_CFLAGS) -c $< -o $@
	@$(R2_RT_STEP)

$(BUILD)/audio.o: $(AUDIO_SRC) ../../include/luaport_audio_ext.h | $(BUILD)
	$(CC) $(SRCFLAGS) -c $< -o $@

# G5: the copy includes "audio_mix.h"/"assets.h" from this directory (-I.) and the
# runtime's audio.h/platform.h through -I$(RT)/runtime (the same headers the
# protected original reached by a relative path).
$(BUILD)/audio_mix.o: $(AMIX_SRC) audio_mix.h ../../include/luaport_audio_ext.h | $(BUILD)
	$(CC) $(SRCFLAGS) -I. -c $< -o $@

$(BUILD)/$(TARGET).elf: $(OBJS) | $(BUILD)
	$(CC) $(OBJS) $(LDFLAGS) -o $@

$(BUILD)/$(TARGET).bin: $(BUILD)/$(TARGET).elf
	# REV3.4 FIX: Dropped `-j .text -j .rodata -j .data`. With the explicit
	# -j list objcopy emits ONLY those named sections and skips .rela.dyn,
	# which lives in the R-X PT_LOAD segment between .text and .data per
	# runtime/linker.ld.  Result: at runtime the bootloader walks 0x2A0
	# zero bytes in place of the 28 R_X86_64_RELATIVE entries, classifies
	# every one as skipped non-RELATIVE, and leaves 28 .data function/data
	# pointers holding their link-time offsets (~0x5a8b..0x6578).  First
	# dereference of any of them faults, which the REV3.3.1 hardware log
	# reproduced exactly (crash after plat_audio_init, before any UDP line
	# from the render loop).  The frozen Reusable-Runtime Makefile uses
	# plain `objcopy -O binary` for every shipping consumer; honoring the
	# LOAD program headers is what pulls .rela.dyn into the binary.
	$(OBJCOPY) -O binary $< $@

all: $(BUILD)/$(TARGET).bin size

size: $(BUILD)/$(TARGET).bin
	@wc -c $(BUILD)/$(TARGET).bin
	@$(READELF) -S $(BUILD)/$(TARGET).elf | head -40 || true

verify: $(BUILD)/$(TARGET).elf
	@echo "---- undefined symbols (link-time unresolved; should be empty) ----"
	@$(NM) -u $(BUILD)/$(TARGET).elf | sort -u || true
	@echo "---- entry point ----"
	@$(READELF) -h $(BUILD)/$(TARGET).elf | grep "Entry point" || true

clean:
	rm -rf $(BUILD)

.PHONY: all size verify clean
