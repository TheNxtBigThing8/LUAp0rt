# LUAp0rt SNES consumer, DIRECT-LAUNCH variant (S1).
#
# Builds the pinned SNES source snapshot (../snes_lakesnes, byte-identical to the
# research tree; see its PINNED_SOURCE.sha256; it rebuilds the hardware-accepted
# snes.bin 6ba82b3d... byte for byte) with exactly TWO objects replaced:
#   snesmain.o  from ./main.c (the direct-launch copy of apps/snes/main.c), and
#   audio.o     from ../../runtime_patch/audio.c (G4: the ONE controlled copy of
#               runtime/audio.c that the frontend and gba_direct build too --
#               one session audio port handed across images).
# Every other object is compiled from the pinned sources with the pinned
# Makefile's flags, written out below VERBATIM; `make pinproof` builds the
# pinned image through these same rules and must give 6ba82b3d... again.
#
# Nothing is written into ../snes_lakesnes: all outputs land in $(BUILD).
#
#   make            pinned objects + direct main + patched audio + link + checks + .bin
#   make pinproof   the pinned image through these rules (must equal 6ba82b3d...)
#   make verify     nm / readelf gates
#
# No `send` target: hardware transmission is the operator's.

SHELL   := /bin/bash
CC      ?= gcc
OBJCOPY ?= objcopy
READELF ?= readelf
OBJDUMP ?= objdump
NM      ?= nm
PYTHON  ?= python3 -B

PINROOT := $(abspath ../../../native/consumers/snes_lakesnes)
PIN     := $(PINROOT)/LUAp0rt_SNES_LakeSnes
RT      := $(PINROOT)/LUAport_Reusable_Runtime_layer
VENDOR  := $(PIN)/core/lakesnes-luap0rt
BUILD   ?= ../../../build/snes_direct
B       := $(abspath $(BUILD))
INC     := $(abspath ../../../native/include)
SRC     := $(abspath main.c)
AUDIO_SRC := $(abspath ../../../native/runtime_patch/audio.c)
PIN_SHA := 6ba82b3de8852f1f4e8bf9760be9cb3276e7ac329ce1ef9308fb31e3818c3ac0

# ---- VERBATIM from the pinned Makefile (BASEFLAGS, include worlds, flag sets) ----
BASEFLAGS = -Os -ffreestanding -fno-stack-protector -fno-builtin \
            -fpie -mno-red-zone -fomit-frame-pointer -fcf-protection=none \
            -fno-exceptions -fno-unwind-tables -fno-asynchronous-unwind-tables \
            -fno-strict-aliasing -fvisibility=hidden
SESSION_DEFINE = -DLUAPORT_SESSION_REUSE
CORE_INC    = -I$(VENDOR) -I$(RT)/runtime/libc
ADAPTER_INC = -I$(PIN)/adapters/snes -I$(VENDOR) -I$(RT)/runtime/libc -I$(RT)/runtime
MAIN_INC    = -I$(RT)/runtime/libc -I$(RT)/runtime -I$(PIN)/adapters/snes -I$(PIN)/apps/snes
RT_INC      = -I$(RT)/runtime/libc -I$(RT)/runtime
CORE_OPT     = -O2
COREFLAGS    = $(BASEFLAGS) $(CORE_OPT) $(CORE_INC) -Wall -Wno-unused-function
ADAPTERFLAGS = $(BASEFLAGS) $(ADAPTER_INC) -Wall -Wno-unused-function
MAINFLAGS    = $(BASEFLAGS) $(MAIN_INC)    -Wall -Wno-unused-function $(SESSION_DEFINE)
RTFLAGS      = $(BASEFLAGS) $(RT_INC)      -Wall -Wno-unused-function $(SESSION_DEFINE)
# The two replaced objects see the shared LUAp0rt headers as well (luaport_launch.h, luaport_audio_ext.h).
ZOOM1 ?= 0
ZDIR := $(abspath .)
ifeq ($(ZOOM1),1)
DIRECTMAINFLAGS = $(BASEFLAGS) -I$(ZDIR) -I$(abspath ../include) $(MAIN_INC) -Wall -Wno-unused-function $(SESSION_DEFINE) -I$(INC) -DSNES_ZOOM1=1
else
DIRECTMAINFLAGS = $(MAINFLAGS) -I$(INC)
endif
DIRECTAUDIOFLAGS = $(RTFLAGS) -I$(INC)

LDFLAGS_BASE = -T $(RT)/runtime/linker.ld -nostdlib -nostartfiles -static-pie \
               -Wl,--build-id=none -Wl,-z,norelro -Wl,--orphan-handling=error

ADAPTER_SRCS = snes_core snes_store snes_rom snes_present snes_input snes_audio snes_save snes_chip
CORE_SRCS    = apu cart cpu dma dsp input ppu snes snes_other spc statehandler chip_detect
P := $(B)/pin
PIN_RT_A   = $(P)/shim.o $(P)/gfx.o $(P)/platform.o
PIN_RT_B   = $(P)/savedata.o
PIN_REST   = $(addprefix $(P)/,$(addsuffix .o,$(ADAPTER_SRCS))) $(addprefix $(P)/lake_,$(addsuffix .o,$(CORE_SRCS)))
# S1P1 SPLASH BEGIN
# S1P1 (2026-11-25) change 3: SPLASH_HELD=1 keeps the frontend's launch splash on screen until the first game frame.
# The video service's two reuse fills are skipped when the frontend says its splash is showing (LPL_RQ_SPLASH_HELD,
# passed as ext->_pad to ../gba_direct/platform.c = the pinned runtime platform.c plus exactly that one condition, the
# GBA consumer's G3a copy), the legacy STARTING / READY screens are not drawn then, and the first game frame goes to
# the buffer that is not on screen. Failure screens are unchanged. Default 0: the build is unchanged.
SPLASH_HELD ?= 0
ifeq ($(SPLASH_HELD),1)
DIRECTMAINFLAGS += -DSNES_DIRECT_SPLASH_HELD=1
DIRECT_RT_A = $(P)/shim.o $(P)/gfx.o $(B)/platform_g3a.o
else
DIRECT_RT_A = $(PIN_RT_A)
endif
G3A_SRC := $(abspath ../../../native/consumers/gba_direct/platform.c)
# S1P1 SPLASH END

all: $(B)/snes_direct.bin

$(P):
	mkdir -p $(P)

# pinned objects, pinned flags (compiled from the pinned paths; the object names follow the pinned Makefile)
$(P)/snesmain.o: $(PIN)/apps/snes/main.c | $(P)
	cd $(PIN) && $(CC) $(MAINFLAGS) -c $< -o $@
$(P)/shim.o: $(RT)/runtime/shim.c | $(P)
	cd $(PIN) && $(CC) $(RTFLAGS) -c $< -o $@
$(P)/gfx.o: $(RT)/runtime/gfx.c | $(P)
	cd $(PIN) && $(CC) $(RTFLAGS) -c $< -o $@
$(P)/platform.o: $(RT)/runtime/platform.c | $(P)
	cd $(PIN) && $(CC) $(RTFLAGS) -c $< -o $@
$(P)/audio.o: $(RT)/runtime/audio.c | $(P)
	cd $(PIN) && $(CC) $(RTFLAGS) -c $< -o $@
$(P)/savedata.o: $(RT)/runtime/savedata.c | $(P)
	cd $(PIN) && $(CC) $(RTFLAGS) -c $< -o $@
ifeq ($(ZOOM1),1)
$(P)/snes_present.o: $(ZDIR)/snes_present.c $(ZDIR)/snes_present.h | $(P)
	cd $(PIN) && $(CC) $(BASEFLAGS) -I$(ZDIR) $(ADAPTER_INC) -Wall -Wno-unused-function -c $(ZDIR)/snes_present.c -o $@
endif
$(P)/snes_%.o: $(PIN)/adapters/snes/snes_%.c | $(P)
	cd $(PIN) && $(CC) $(ADAPTERFLAGS) -c $< -o $@
$(P)/lake_%.o: $(VENDOR)/%.c | $(P)
	cd $(PIN) && $(CC) $(COREFLAGS) -c $< -o $@

# the two replaced objects
$(B)/snesmain_direct.o: main.c $(INC)/luaport_launch.h $(INC)/luaport_audio_ext.h $(wildcard ../include/*.h) | $(P)
	cd $(PIN) && $(CC) $(DIRECTMAINFLAGS) -c $(SRC) -o $@
$(B)/audio_direct.o: $(AUDIO_SRC) $(INC)/luaport_audio_ext.h | $(P)
	cd $(PIN) && $(CC) $(DIRECTAUDIOFLAGS) -c $(AUDIO_SRC) -o $@
# S1P1 SPLASH BEGIN
$(B)/platform_g3a.o: $(G3A_SRC) | $(P)
	cd $(PIN) && $(CC) $(RTFLAGS) -c $(G3A_SRC) -o $@
# S1P1 SPLASH END

# the pinned link order: main first, then shim gfx platform audio savedata, adapters, core
# S1P1 SPLASH BEGIN
$(B)/snes_direct.elf: $(B)/snesmain_direct.o $(DIRECT_RT_A) $(B)/audio_direct.o $(PIN_RT_B) $(PIN_REST)
	cd $(PIN) && $(CC) $(BASEFLAGS) $(LDFLAGS_BASE) -Wl,-Map=$(B)/snes_direct.map -o $@ \
	    $(B)/snesmain_direct.o $(DIRECT_RT_A) $(B)/audio_direct.o $(PIN_RT_B) $(PIN_REST)
ifeq (0,1)
# S1P1 SPLASH END
$(B)/snes_direct.elf: $(B)/snesmain_direct.o $(PIN_RT_A) $(B)/audio_direct.o $(PIN_RT_B) $(PIN_REST)
	cd $(PIN) && $(CC) $(BASEFLAGS) $(LDFLAGS_BASE) -Wl,-Map=$(B)/snes_direct.map -o $@ \
	    $(B)/snesmain_direct.o $(PIN_RT_A) $(B)/audio_direct.o $(PIN_RT_B) $(PIN_REST)
# S1P1 SPLASH BEGIN
endif
# S1P1 SPLASH END

$(B)/snes_direct.bin: $(B)/snes_direct.elf
	cd $(PIN) && READELF="$(READELF)" OBJDUMP="$(OBJDUMP)" sh tools/check_image.sh $<
	$(OBJCOPY) -O binary $< $@
	@wc -c $@

# the method proof: the pinned main.c and the pinned audio.c through the SAME rules
pinproof: $(P)/snesmain.o $(PIN_RT_A) $(P)/audio.o $(PIN_RT_B) $(PIN_REST)
	cd $(PIN) && $(CC) $(BASEFLAGS) $(LDFLAGS_BASE) -Wl,-Map=$(B)/pinproof.map -o $(B)/pinproof.elf \
	    $(P)/snesmain.o $(PIN_RT_A) $(P)/audio.o $(PIN_RT_B) $(PIN_REST)
	$(OBJCOPY) -O binary $(B)/pinproof.elf $(B)/pinproof.bin
	@got=$$(sha256sum $(B)/pinproof.bin | cut -c1-64); \
	 if [ "$$got" = "$(PIN_SHA)" ]; then echo "PINPROOF: these rules rebuild the pinned snes.bin $(PIN_SHA) byte for byte"; \
	 else echo "PINPROOF FAILED: $$got"; exit 1; fi

verify: $(B)/snes_direct.elf
	@echo "---- undefined symbols (must be empty) ----"
	@$(NM) -u $< | sort -u
	@echo "---- entry / geometry ----"
	@$(READELF) -h $< | grep "Entry point"
	@$(NM) $< | grep -E " (__data_load|__data_start|__bss_end|_start|memcmp)$$"

.PHONY: all pinproof verify
