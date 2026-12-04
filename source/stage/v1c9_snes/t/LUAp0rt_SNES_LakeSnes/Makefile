# LUAp0rt SNES -- THE LAKESNES CONSUMER BUILD
#
#   make hash-before   verify the frozen LUAp0rt anchors + the vendor copy (read-only)
#   make objs          compile every intended object into build/
#   make link          link, and FAIL on any undefined reference
#   make bin           check_image + objcopy + size report
#   make verify        undefined-symbol, relocation, PIE, symbol-type, closure,
#                      forbidden, entry (_start == 0x0), runtime-isolation and
#                      donor-frontend scans
#   make jit-gate      colour the JIT footprint against the S1J hardware evidence
#   make lua           package build/snes.lua from lua/snes.lua.in (mklua, in place)
#   make send PS5_IP=  transmit script + blob with the frozen tools/send.py
#   make hash-after    re-verify anchors and the vendor copy
#   make clean         removes build/ ONLY
#
# READ-ONLY INPUTS. The frozen runtime is compiled IN PLACE from
# ../LUAport_Reusable_Runtime_layer (runtime/shim.c, gfx.c, platform.c,
# audio.c, savedata.c, linker.ld, tools/mklua.py, tools/send.py). Nothing here
# writes into that tree. The SNES core is compiled from the LUAp0rt-owned
# LakeSnes fork core/lakesnes-luap0rt (SNES-C0; provenance/fork-ledger.txt);
# vendor/lakesnes remains the FROZEN donor snapshot (LAKESNES_PROVENANCE.md),
# verified by vendor-check, which now also runs the C0 fork gate.
#
# Build model: the frozen Makefile's M16C target (BASEFLAGS verbatim, every
# object named on the link line, no --gc-sections, -static-pie, orphan
# sections are errors, map file kept) and the S1 workspace's in-place runtime
# compilation.

SHELL   := /bin/bash
RT      := ../LUAport_Reusable_Runtime_layer
# SNES-C0: the compiled core is the LUAp0rt fork; the donor snapshot is frozen.
VENDOR  := core/lakesnes-luap0rt
DONORV  := vendor/lakesnes

CC      ?= gcc
HOSTCC  ?= gcc
OBJCOPY ?= objcopy
READELF ?= readelf
OBJDUMP ?= objdump
NM      ?= nm
PYTHON  ?= python3 -B

# The LUAp0rt JIT design budget (frozen Makefile:53) and the SNES arena.
JIT_LIMIT  := 524288
ARENA_SIZE := 16777216

BUILD  := build
TARGET := snes
# ELF/BIN/BUILD may NEVER come from the command line or the environment: the
# link recipe writes to $(ELF), so an override such as `make entry-gate
# ELF=<foreign path>` would link OVER that path if it is older than the
# objects. That happened once (2026-09-23) to a frozen-tree file.
ifneq ($(origin ELF),undefined)
  $(error ELF may not be overridden (origin: $(origin ELF)))
endif
ifneq ($(origin BIN),undefined)
  $(error BIN may not be overridden (origin: $(origin BIN)))
endif
ifneq ($(origin BUILD),file)
  $(error BUILD may not be overridden (origin: $(origin BUILD)))
endif
ELF    := $(BUILD)/$(TARGET).elf
BIN    := $(BUILD)/$(TARGET).bin
MAP    := $(BUILD)/$(TARGET).map
LUA_TEMPLATE := lua/snes.lua.in
LUA_OUT      := $(BUILD)/$(TARGET).lua

# ------------------------------------------------------------------ flags --
# BASEFLAGS verbatim from the frozen LUAp0rt Makefile:59-62.
BASEFLAGS = -Os -ffreestanding -fno-stack-protector -fno-builtin \
            -fpie -mno-red-zone -fomit-frame-pointer -fcf-protection=none \
            -fno-exceptions -fno-unwind-tables -fno-asynchronous-unwind-tables \
            -fno-strict-aliasing -fvisibility=hidden

# shim.o carries arena_mark()/arena_rewind() behind this define (runtime/shim.h),
# exactly as M16C compiles it; the app sees the declarations through the same
# define.
SESSION_DEFINE = -DLUAPORT_SESSION_REUSE

# Include paths, by translation-unit world:
#   core      : the vendor copy + the shim's libc headers. NO runtime/ (core.h)
#               and NO donor src/ (its own core.h / shims) are visible.
#   adapters  : adapters/snes + vendor (public core headers) + runtime.
#   app       : runtime + adapters/snes. NO vendor path: main.c never includes
#               a core header (snes_core.h keeps the core opaque).
#   runtime   : exactly what the frozen tree gives them.
CORE_INC    = -I$(VENDOR) -I$(RT)/runtime/libc
ADAPTER_INC = -Iadapters/snes -I$(VENDOR) -I$(RT)/runtime/libc -I$(RT)/runtime
MAIN_INC    = -I$(RT)/runtime/libc -I$(RT)/runtime -Iadapters/snes -Iapps/snes
RT_INC      = -I$(RT)/runtime/libc -I$(RT)/runtime

# OPTIMIZATION 2 (2026-09-24): the vendored LakeSnes core objects ONLY are
# compiled at -O2. BASEFLAGS stays verbatim (-Os); gcc honours the LAST
# optimisation flag, so appending -O2 here overrides -Os for lake_*.o and for
# nothing else. Runtime, adapter and app objects keep BASEFLAGS unchanged.
# Measured reason: CORE was 58% of the frame after Optimization 1 (§9f).
CORE_OPT     = -O2
COREFLAGS    = $(BASEFLAGS) $(CORE_OPT) $(CORE_INC) -Wall -Wno-unused-function
ADAPTERFLAGS = $(BASEFLAGS) $(ADAPTER_INC) -Wall -Wno-unused-function
MAINFLAGS    = $(BASEFLAGS) $(MAIN_INC)    -Wall -Wno-unused-function $(SESSION_DEFINE)
# MEASUREMENT-ONLY build: `make PROFILE=1 ...` compiles the play-loop phase
# timers in apps/snes/main.c (SNES_PROFILE). Never the shipping baseline.
ifeq ($(PROFILE),1)
  MAINFLAGS += -DSNES_PROFILE
endif
RTFLAGS      = $(BASEFLAGS) $(RT_INC)      -Wall -Wno-unused-function $(SESSION_DEFINE)

LDFLAGS = -T $(RT)/runtime/linker.ld -nostdlib -nostartfiles -static-pie \
          -Wl,--build-id=none -Wl,-z,norelro \
          -Wl,--orphan-handling=error \
          -Wl,-Map=$(MAP)

# ---------------------------------------------------------------- objects --
# snesmain.o is FIRST on the line: under -static-pie the linker synthesises its
# zero-sized dynamic sections in the FIRST input object (linker.ld comment).
RT_OBJS = $(BUILD)/shim.o $(BUILD)/gfx.o $(BUILD)/platform.o \
          $(BUILD)/audio.o $(BUILD)/savedata.o

ADAPTER_SRCS = snes_core snes_store snes_rom snes_present snes_input snes_audio snes_save snes_chip
ADAPTER_OBJS = $(addprefix $(BUILD)/,$(addsuffix .o,$(ADAPTER_SRCS)))

CORE_SRCS = apu cart cpu dma dsp input ppu snes snes_other spc statehandler chip_detect
CORE_OBJS = $(addprefix $(BUILD)/lake_,$(addsuffix .o,$(CORE_SRCS)))

OBJS = $(BUILD)/snesmain.o $(RT_OBJS) $(ADAPTER_OBJS) $(CORE_OBJS)

RT_HEADERS = $(RT)/runtime/core.h $(RT)/runtime/shim.h $(RT)/runtime/gfx.h \
             $(RT)/runtime/platform.h $(RT)/runtime/audio.h $(RT)/runtime/savedata.h \
             $(RT)/runtime/boot.inc $(RT)/runtime/fault.inc $(RT)/runtime/tables.h
ADAPTER_HEADERS = $(wildcard adapters/snes/*.h)
CORE_HEADERS    = $(wildcard $(VENDOR)/*.h)

# Compile with the warnings captured beside the object; a non-zero compiler
# exit still fails the rule.
define COMPILE
	@$(1) -c $(2) -o $(3) 2> $(3).warn; st=$$?; \
	 if [ -s $(3).warn ]; then echo "== $(3): warnings"; cat $(3).warn; fi; \
	 exit $$st
endef

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/snesmain.o: apps/snes/main.c $(ADAPTER_HEADERS) $(RT_HEADERS) | $(BUILD)
	$(call COMPILE,$(CC) $(MAINFLAGS),$<,$@)

$(BUILD)/shim.o: $(RT)/runtime/shim.c $(RT_HEADERS) | $(BUILD)
	$(call COMPILE,$(CC) $(RTFLAGS),$<,$@)
$(BUILD)/gfx.o: $(RT)/runtime/gfx.c $(RT_HEADERS) | $(BUILD)
	$(call COMPILE,$(CC) $(RTFLAGS),$<,$@)
$(BUILD)/platform.o: $(RT)/runtime/platform.c $(RT_HEADERS) | $(BUILD)
	$(call COMPILE,$(CC) $(RTFLAGS),$<,$@)
$(BUILD)/audio.o: $(RT)/runtime/audio.c $(RT_HEADERS) | $(BUILD)
	$(call COMPILE,$(CC) $(RTFLAGS),$<,$@)
$(BUILD)/savedata.o: $(RT)/runtime/savedata.c $(RT_HEADERS) | $(BUILD)
	$(call COMPILE,$(CC) $(RTFLAGS),$<,$@)

$(BUILD)/snes_%.o: adapters/snes/snes_%.c $(ADAPTER_HEADERS) $(CORE_HEADERS) $(RT_HEADERS) | $(BUILD)
	$(call COMPILE,$(CC) $(ADAPTERFLAGS),$<,$@)

$(BUILD)/lake_%.o: $(VENDOR)/%.c $(CORE_HEADERS) | $(BUILD)
	$(call COMPILE,$(CC) $(COREFLAGS),$<,$@)

objs: $(OBJS)

# ------------------------------------------------------------------- link --
$(ELF): $(OBJS) $(RT)/runtime/linker.ld | $(BUILD)
	@$(CC) $(BASEFLAGS) $(LDFLAGS) -o $@ $(OBJS) > $(BUILD)/link.log 2>&1; \
	 st=$$?; \
	 undef=$$(grep -oE "undefined reference to .[^']+'" $(BUILD)/link.log \
	          | sed -E "s/.*to .//; s/'$$//" | sort -u); \
	 if [ $$st -ne 0 ]; then cat $(BUILD)/link.log; \
	    echo "SNES LINK FAILED: linker exit $$st"; exit $$st; fi; \
	 if [ -n "$$undef" ]; then echo "SNES LINK FAILED: undefined references despite exit 0"; \
	    echo "$$undef" | sed "s/^/  /"; exit 1; fi; \
	 echo "SNES LINK OK: linker exit 0, no undefined references"

link: $(ELF)
elf:  $(ELF)

$(BIN): $(ELF)
	@READELF="$(READELF)" OBJDUMP="$(OBJDUMP)" sh tools/check_image.sh $<
	$(OBJCOPY) -O binary $< $@
	@$(PYTHON) tools/sizereport.py $(ELF) $@ --map $(MAP) --budget $(JIT_LIMIT) --arena $(ARENA_SIZE)

bin: $(BIN)

all: $(BIN)

size: $(ELF) $(BIN)
	@$(PYTHON) tools/sizereport.py $(ELF) $(BIN) --map $(MAP) --budget $(JIT_LIMIT) --arena $(ARENA_SIZE)

# ---------------------------------------------------------------- gates ----
undef-check: $(ELF)
	@u=$$($(NM) -u $(ELF)); if [ -n "$$u" ]; then echo "UNRESOLVED IN IMAGE:"; echo "$$u"; exit 1; fi; \
	 echo "nm -u $(ELF): empty (zero unresolved symbols)"

# THE JIT GATE, from the S1J hardware evidence: a fresh host provided 3
# adjacent 256 KiB mappings and the 4th failed.
#   <= 0x80000 GREEN (2 mappings or fewer)
#   <= 0xC0000 YELLOW (3 mappings; no demonstrated headroom)
#   >  0xC0000 RED -- STOP, do not send.
jit-gate: $(ELF)
	@ds=$$($(READELF) -sW $(ELF) | awk '$$8 == "__data_start" { print $$2 }'); \
	 jit=$$(( ( 0x$$ds + 0x3FFF ) & ~0x3FFF )); maps=$$(( ( jit + 0x3FFFF ) / 0x40000 )); \
	 printf "JIT footprint 0x%X (%d B) -> %d mapping(s) of 256 KiB\n" $$jit $$jit $$maps; \
	 if [ $$jit -le $$((0x80000)) ]; then echo "JIT GATE: GREEN"; \
	 elif [ $$jit -le $$((0xC0000)) ]; then echo "JIT GATE: YELLOW -- 3 mappings, no demonstrated headroom"; \
	 else echo "JIT GATE: RED -- STOP"; exit 1; fi

# THE ENTRY GATE (added after hardware attempt 1, 2026-09-23): the loader calls
# offset 0 of the JIT mapping and boot.inc takes &_start as the image base, so
# _start must exist, be a FUNC, and sit at exactly 0x0 -- and the ELF entry
# point must agree. Attempt 1 shipped _start at 0xC9C and crashed the host.
entry-gate: $(ELF)
	@line=$$($(READELF) -sW $(ELF) | awk '$$8 == "_start" { print $$2, $$4 }'); \
	 if [ -z "$$line" ]; then echo "ENTRY GATE: FAIL -- no _start symbol"; exit 1; fi; \
	 addr=$$(echo "$$line" | awk '{ print $$1 }'); kind=$$(echo "$$line" | awk '{ print $$2 }'); \
	 ep=$$($(READELF) -hW $(ELF) | awk '/Entry point address/ { print $$4 }'); \
	 first=$$($(READELF) -sW $(ELF) | awk '$$4 == "FUNC" { print $$2, $$8 }' | sort | head -1 | awk '{ print $$2 }'); \
	 echo "_start = 0x$$addr ($$kind); ELF entry = $$ep; lowest FUNC = $$first"; \
	 if [ "$$kind" != "FUNC" ]; then echo "ENTRY GATE: FAIL -- _start is not a FUNC"; exit 1; fi; \
	 if [ $$((0x$$addr)) -ne 0 ]; then echo "ENTRY GATE: FAIL -- _start is not at 0x0"; exit 1; fi; \
	 if [ $$(($$ep)) -ne 0 ]; then echo "ENTRY GATE: FAIL -- ELF entry point is not 0x0"; exit 1; fi; \
	 if [ "$$first" != "_start" ]; then echo "ENTRY GATE: FAIL -- lowest FUNC is $$first, not _start"; exit 1; fi; \
	 echo "ENTRY GATE: PASS -- _start is the first byte of .text"

bss-gate: $(ELF)
	@bs=$$($(READELF) -sW $(ELF) | awk '$$8 == "__bss_start" { print $$2 }'); \
	 be=$$($(READELF) -sW $(ELF) | awk '$$8 == "__bss_end"   { print $$2 }'); \
	 bss=$$(( 0x$$be - 0x$$bs )); echo ".bss $$bss bytes (ceiling 2097152)"; \
	 if [ $$bss -ge 2097152 ]; then echo "BSS GATE: FAIL"; exit 1; fi; echo "BSS GATE: PASS"

# Runtime isolation: the frozen generic runtime must carry NO SNES coupling.
runtime-isolation:
	@if grep -rniE 'snes|lakesnes|\.sfc|\.smc' $(RT)/runtime; then \
	    echo "RUNTIME ISOLATION FAILED: SNES coupling found in the frozen runtime"; exit 1; fi; \
	 echo "runtime isolation: no snes/lakesnes/.sfc/.smc in $(RT)/runtime"

# Donor-frontend leakage: nothing from SnesC0re's PS5 frontend may reach the
# image (its FTP server, its runtime, its audio/video backends, its save paths).
donor-frontend-scan: $(ELF)
	@if $(NM) $(ELF) | grep -E ' (ftp_|snes_runtime_|snes_host_|audio_push|audio_flush|flush_battery_save|diag_log)'; then \
	    echo "DONOR FRONTEND LEAKED"; exit 1; fi; \
	 if grep -rniE 'ftp|emu_shared|snes_runtime|snes_main|widescreen' adapters/snes apps/snes; then \
	    echo "DONOR FRONTEND REFERENCED IN SOURCE"; exit 1; fi; \
	 echo "donor-frontend scan: clean"

verify: $(ELF) undef-check
	@echo "== image position independence =="
	@READELF="$(READELF)" OBJDUMP="$(OBJDUMP)" sh tools/check_image.sh $(ELF)
	@echo "== relocations =="
	@$(PYTHON) tools/verify_reloc.py $(ELF) $(OBJS) | tail -14
	@echo "== symbol kinds =="
	@$(PYTHON) tools/check_symtypes.py $(OBJS) | tail -6
	@echo "== closure and leakage (--core snes) =="
	@$(PYTHON) tools/check_closure.py --core snes $(OBJS)
	@echo "== forbidden symbols and the .bss tripwire =="
	@$(PYTHON) tools/check_forbidden.py $(ELF) $(OBJS)
	@echo "== grep gate: no gpsp / gba_ in the SNES adapter or app =="
	@if grep -rniE 'gpsp|gba_' adapters/snes apps/snes; then echo "GREP GATE FAILED"; exit 1; fi; \
	 echo "grep gate clean"
	@$(MAKE) --no-print-directory entry-gate runtime-isolation donor-frontend-scan jit-gate bss-gate
	@echo "== SNES VERIFY OK =="

warnings: $(OBJS)
	@echo "== warning census =="; \
	 for w in $(BUILD)/*.warn; do [ -s $$w ] && { echo "--- $$w"; cat $$w; }; done; true

# ------------------------------------------------------------ freeze gates --
ANCHORS = \
 "16580c9060a9b172732c5781f467a6006963620813ef0588ad04dc7e801efaf2  $(RT)/build/m16c/m16cgpsp.bin" \
 "16580c9060a9b172732c5781f467a6006963620813ef0588ad04dc7e801efaf2  $(RT)/release/luap0rt-gba-v0.0.1/binary/m16cgpsp.bin" \
 "e9925161d48f65660bbc89cdd9bd9fb6fb98f6b48431a80b44c500395d6d824a  $(RT)/build/m13c/m13cgpsp.bin" \
 "e9925161d48f65660bbc89cdd9bd9fb6fb98f6b48431a80b44c500395d6d824a  $(RT)/release/luap0rt-gba-v0.0.1/evidence/m13c-baseline/m13cgpsp.bin" \
 "fbb499b772f4f709694fdc66dfefc6694ef417b891fed4627baf5058f6245f75  $(RT)/Makefile" \
 "ca8224fe3c055ec4b6a2b732685367d3dc1ea7ea73cde772e020f9d436a4dbb6  $(RT)/runtime/tables.h"

hash-check:
	@for a in $(ANCHORS); do echo "$$a"; done | sha256sum -c

# The FROZEN donor snapshot must still equal the provenance record and the
# donor's src/snes, file for file (the unchanged donor gate); the recorded C0
# fork base must equal the live donor; and every fork file must be
# donor-identical or explicitly ledgered (tools/forkgate.py).
vendor-check:
	@(cd $(DONORV) && sha256sum *.c *.h) | sed 's# \*# #' > $(BUILD)/vendor.now 2>/dev/null || true
	@sed -n '/^```$$/,/^```$$/p' vendor/LAKESNES_PROVENANCE.md | grep -E '^[0-9a-f]{64}' | head -21 \
	   | sed 's# \*# #' | (cd $(DONORV) && sha256sum -c --quiet) && echo "VENDOR: 21 LakeSnes files unchanged vs. provenance record"
	@(cd $(DONORV) && sha256sum *.c *.h) | diff -q - <(cd ../SnesC0re-main/SnesC0re-main/src/snes && sha256sum *.c *.h) >/dev/null \
	   && echo "VENDOR: byte-identical to the donor src/snes" || { echo "VENDOR DIFFERS FROM DONOR"; exit 1; }
	@(cd $(DONORV) && sha256sum *.c *.h | LC_ALL=C sort -k2) | diff -q - provenance/donor-at-copy.sha256 >/dev/null \
	   && echo "VENDOR: provenance/donor-at-copy.sha256 == the live donor (fork base intact)" \
	   || { echo "FORK BASE RECORD DIFFERS FROM DONOR"; exit 1; }
	@$(PYTHON) tools/forkgate.py

fork-gate:
	@$(PYTHON) tools/forkgate.py

# ------------------------------------------------- SNES-C0 detector suite --
fixtures: | $(BUILD)
	@$(PYTHON) tools/mkfixtures.py $(BUILD)/fixtures

$(BUILD)/host_detect: tests/host_detect.c $(VENDOR)/chip_detect.c adapters/snes/snes_chip.c \
                      $(VENDOR)/chip_detect.h adapters/snes/snes_chip.h | $(BUILD)
	@$(HOSTCC) -O1 -Wall -Wextra -Wno-unused-parameter -I$(VENDOR) -Iadapters/snes \
	   -o $@ tests/host_detect.c $(VENDOR)/chip_detect.c adapters/snes/snes_chip.c 2> $(BUILD)/host_detect.warn; st=$$?; \
	 if [ -s $(BUILD)/host_detect.warn ]; then cat $(BUILD)/host_detect.warn; echo "HOST DETECT: warnings present -- FAIL"; exit 1; fi; exit $$st

detect-test: fixtures $(BUILD)/host_detect
	@$(BUILD)/host_detect $(BUILD)/fixtures

mutate-c0:
	@$(PYTHON) tools/mutate_c0.py

hash-before: | $(BUILD)
	@$(MAKE) --no-print-directory hash-check vendor-check
	@echo "FREEZE GATE (before): anchors and vendor copy OK"

hash-after: | $(BUILD)
	@$(MAKE) --no-print-directory hash-check vendor-check
	@echo "FREEZE GATE (after): anchors and vendor copy unchanged"

# -------------------------------------------------------------- packaging --
lua: $(BIN) $(ELF)
	@$(PYTHON) $(RT)/tools/mklua.py $(LUA_TEMPLATE) $(BIN) $(LUA_OUT) $(ELF)
	@echo "SNES LUA OK: $(LUA_OUT)"

send: $(LUA_OUT)
ifndef PS5_IP
	$(error PS5_IP is not set -- use: make send PS5_IP=<console address>)
endif
	$(PYTHON) $(RT)/tools/send.py $(PS5_IP) $(LUA_OUT) $(BIN)

$(LUA_OUT): lua

clean:
	rm -rf $(BUILD)

.PHONY: objs link elf bin all size undef-check entry-gate jit-gate bss-gate runtime-isolation \
        donor-frontend-scan verify warnings hash-check vendor-check fork-gate fixtures \
        detect-test mutate-c0 hash-before hash-after lua send clean
