# LUAp0rt GBA consumer, DIRECT-LAUNCH variant (G1).
#
# Builds the pinned GBA source snapshot (../gba_m16c, byte-identical to the
# reference tree; see its PINNED_SOURCE.sha256) with exactly ONE object
# replaced: m16cmain.o is compiled from ./main.c (the direct-launch copy of
# apps/m16cgpsp/main.c) instead of the pinned one. Every other object is built
# by the pinned Makefile itself, with the pinned flags, and is therefore the
# object the hardware-qualified binary 782cd0b4... was linked from.
#
# G3a (P1): platform.o is ALSO built here, from ./platform.c -- the pinned
# runtime/platform.c with one added condition around the two display-reuse
# fills (see the comment in that file). Same flags as the pinned rule.
#
# G4: audio.o is ALSO built here, from ../../runtime_patch/audio.c -- the ONE
# controlled copy of runtime/audio.c that the frontend builds too (session
# audio port handed across images; close result logged). Same flags.
#
# Nothing is written into ../gba_m16c: all outputs land in $(BUILD).
#
#   make            pinned objects + direct main + link + image check + .bin
#   make verify     nm / readelf gates
#
# No `send` target: hardware transmission is the operator's.

CC      ?= cc
OBJCOPY ?= objcopy
READELF ?= readelf
OBJDUMP ?= objdump
NM      ?= nm
PYTHON  ?= python3

PIN   := ../gba_m16c
BUILD ?= ../../../build/gba_direct
B     := $(abspath $(BUILD))
PINB  := $(B)/pin
INC   := $(abspath ../../include)
SRC   := $(abspath main.c)

# VERBATIM from the pinned Makefile's m16cmain.o rule (make -n), plus -I for
# luaport_launch.h. Do not edit one without the other.
MAINFLAGS = -Os -ffreestanding -fno-stack-protector -fno-builtin -fpie \
            -mno-red-zone -fomit-frame-pointer -fcf-protection=none \
            -fno-exceptions -fno-unwind-tables -fno-asynchronous-unwind-tables \
            -fno-strict-aliasing -fvisibility=hidden \
            -Iadapters/gba/include -Iruntime/libc -Iruntime -Iapps/m16cgpsp \
            -Iapps/m13bgpsp -Iadapters/gba -Wall -Wno-unused-function \
            -DLUAPORT_SESSION_REUSE -I$(INC)

# VERBATIM from the pinned Makefile's link rule (make -n).
LINKFLAGS = -Os -ffreestanding -fno-stack-protector -fno-builtin -fpie \
            -mno-red-zone -fomit-frame-pointer -fcf-protection=none \
            -fno-exceptions -fno-unwind-tables -fno-asynchronous-unwind-tables \
            -fno-strict-aliasing -fvisibility=hidden \
            -T runtime/linker.ld -nostdlib -nostartfiles -static-pie \
            -Wl,--build-id=none -Wl,-z,norelro -Wl,--orphan-handling=error

# The pinned link order, with the first object replaced.
PIN_OBJS_A = shim.o gfx.o
PIN_OBJS_B = savedata.o m13store.o gba_library.o \
           gba_fixture.o gba_filestream.o gba_compat.o gba_probe.o gba_bios.o \
           gba_rom.o gba_save.o gba_savefile.o gba_savehdr.o gba_restore.o \
           gba_restorefile.o gba_sramobs.o gba_m8map.o gba_m10map.o gba_exec.o \
           gba_present.o gba_input.o gba_r7input.o gba_audio.o gba_session.o \
           gpsp_cpu.o gpsp_main.o gpsp_gba_memory.o gpsp_video.o gpsp_sound.o \
           gpsp_serial.o gpsp_serial_proto.o gpsp_rfu.o gpsp_gbp.o gpsp_cheats.o \
           gpsp_savestate.o gpsp_input.o

all: $(B)/gba_direct.bin

$(B):
	mkdir -p $(B)

.PHONY: pinobjs
pinobjs: | $(B)
	PYTHONDONTWRITEBYTECODE=1 $(MAKE) -C $(PIN) m16c-objs M16CBUILD=$(PINB)

$(B)/m16cmain_direct.o: main.c ../../include/luaport_launch.h | $(B)
	cd $(PIN) && $(CC) $(MAINFLAGS) -c $(SRC) -o $@

$(B)/platform_direct.o: platform.c | $(B)
	cd $(PIN) && $(CC) $(MAINFLAGS) -c $(abspath platform.c) -o $@

AUDIO_SRC := $(abspath ../../runtime_patch/audio.c)
$(B)/audio_direct.o: $(AUDIO_SRC) ../../include/luaport_audio_ext.h | $(B)
	cd $(PIN) && $(CC) $(MAINFLAGS) -c $(AUDIO_SRC) -o $@

$(B)/gba_direct.elf: pinobjs $(B)/m16cmain_direct.o $(B)/platform_direct.o $(B)/audio_direct.o
	cd $(PIN) && $(CC) $(LINKFLAGS) -Wl,-Map=$(B)/gba_direct.map -o $@ \
	    $(B)/m16cmain_direct.o $(addprefix $(PINB)/,$(PIN_OBJS_A)) $(B)/platform_direct.o $(B)/audio_direct.o $(addprefix $(PINB)/,$(PIN_OBJS_B))

$(B)/gba_direct.bin: $(B)/gba_direct.elf
	cd $(PIN) && READELF="$(READELF)" OBJDUMP="$(OBJDUMP)" sh tools/check_image.sh $<
	$(OBJCOPY) -O binary $< $@
	cd $(PIN) && PYTHONDONTWRITEBYTECODE=1 $(PYTHON) tools/sizereport.py $< $@ \
	    --map $(B)/gba_direct.map --budget 524288 --arena 4194304
	@wc -c $@

verify: $(B)/gba_direct.elf
	@echo "---- undefined symbols (must be empty) ----"
	@$(NM) -u $< | sort -u
	@echo "---- entry / geometry ----"
	@$(READELF) -h $< | grep "Entry point"
	@$(NM) $< | grep -E " (__data_start|__bss_end|_start)$$"

.PHONY: all verify
