# LUAp0rt PS1 consumer, DIRECT-LAUNCH (EXPERIMENTAL). Nothing outside $(BUILD) is written; the workspace runtime and the
# LuaPSX vendor copy are read only.
#   make BUILD=<dir> [SPLASH_HELD=1]
CC      ?= gcc
OBJCOPY ?= objcopy
WS      := $(abspath ../../..)
RT      := $(WS)/native/consumers/snes_lakesnes/LUAport_Reusable_Runtime_layer
INC     := $(WS)/native/include
V       := $(abspath ../vendor/luapsx)
BUILD   ?= /tmp/luaport_psx_build
B       := $(abspath $(BUILD))

# LuaPSX's flags (its Makefile), plus -std=gnu17 and three -Wno-error switches for gcc >= 14 (old C rules).
OLDC      = -std=gnu17 -Wno-error=implicit-function-declaration -Wno-error=incompatible-pointer-types -Wno-error=int-conversion
BASEFLAGS = $(OLDC) -Os -ffreestanding -fno-stack-protector -fno-builtin -fpie -mno-red-zone -fomit-frame-pointer \
            -fcf-protection=none -fno-exceptions -fno-unwind-tables -fno-asynchronous-unwind-tables -fno-strict-aliasing \
            -fvisibility=hidden -mssse3
BASEFLAGS += $(XCFLAGS)       # optional experiment hook, empty by default (e.g. -ffunction-sections -fdata-sections)
PSXINC    = -I$(V)/src/libc -I$(V)/src -I$(V)/psx -I$(V)/psx/include -I$(V)/psx/libpcsxcore -I$(V)/psx/plugins
COREFLAGS = $(BASEFLAGS) $(PSXINC) -DNDEBUG -w -DNO_FRONTEND -DDISABLE_MEM_LUTS=0 -DDRC_DISABLE -DGPULIB_USE_MMAP=1 \
            -DHAVE_PS5_AUDIO -DPSX_TINY_INFLATE -include stdio.h
GLUEFLAGS = $(BASEFLAGS) $(PSXINC) -Wall -Wno-unused-function
RTFLAGS   = $(BASEFLAGS) -I$(RT)/runtime/libc -I$(RT)/runtime -I$(INC) -Wall -Wno-unused-function -DLUAPORT_SESSION_REUSE
LDFLAGS   = -T $(RT)/runtime/linker.ld -nostdlib -nostartfiles -static-pie -Wl,--build-id=none -Wl,-z,norelro
LDFLAGS  += $(XLDFLAGS)       # optional experiment hook, empty by default (e.g. -Wl,--gc-sections)

CORE_SRCS = libpcsxcore/cdriso libpcsxcore/cdrom libpcsxcore/cdrom-async libpcsxcore/cheat libpcsxcore/database \
  libpcsxcore/decode_xa libpcsxcore/mdec libpcsxcore/misc libpcsxcore/plugins libpcsxcore/ppf libpcsxcore/psxbios \
  libpcsxcore/psxcommon libpcsxcore/psxcounters libpcsxcore/psxdma libpcsxcore/psxhw libpcsxcore/psxinterpreter \
  libpcsxcore/psxmem libpcsxcore/psxevents libpcsxcore/r3000a libpcsxcore/sio libpcsxcore/spu libpcsxcore/gpu \
  libpcsxcore/pad libpcsxcore/gte libpcsxcore/gte_nf libpcsxcore/gte_divider plugins/dfsound/dma plugins/dfsound/freeze \
  plugins/dfsound/registers plugins/dfsound/spu plugins/dfsound/out plugins/dfsound/nullsnd plugins/gpulib/gpu \
  plugins/gpulib/vout_pl plugins/gpulib/prim plugins/dfxvideo/gpulib_if frontend/plugin frontend/cspace
GLUE_SRCS = psxglue shimext setjmp inflate             # LuaPSX src/, unchanged
CORE_OBJS = $(addprefix $(B)/core/,$(addsuffix .o,$(CORE_SRCS)))
GLUE_OBJS = $(addprefix $(B)/glue_,$(addsuffix .o,$(GLUE_SRCS)))
OWN_OBJS  = $(B)/main.o $(B)/psx_bridge.o $(B)/psx_saves.o $(B)/psx_audio_lp.o $(B)/psx_blit.o
RT_OBJS   = $(B)/rt_shim.o $(B)/rt_gfx.o $(B)/rt_platform.o $(B)/rt_audio.o $(B)/rt_savedata.o

all: $(B)/psx_direct.bin

$(B) $(B)/core:
	mkdir -p $@

$(B)/core/%.o: $(V)/psx/%.c
	@mkdir -p $(dir $@)
	$(CC) $(COREFLAGS) -c $< -o $@
$(B)/glue_%.o: $(V)/src/%.c | $(B)
	$(CC) $(GLUEFLAGS) -c $< -o $@
$(B)/psx_bridge.o: psx_bridge.c psx_bridge.h | $(B)
	$(CC) $(COREFLAGS) -I. -c $< -o $@
$(B)/psx_audio_lp.o: psx_audio_lp.c | $(B)
	$(CC) $(GLUEFLAGS) -c $< -o $@
$(B)/psx_blit.o: psx_blit.c | $(B)
	$(CC) $(GLUEFLAGS) -c $< -o $@
$(B)/psx_saves.o: psx_saves.c psx_saves.h | $(B)
	$(CC) $(RTFLAGS) -I. -c $< -o $@
$(B)/main.o: main.c psx_bridge.h psx_saves.h ../include/lp_zoom_chord.h | $(B)
	$(CC) $(RTFLAGS) -I. -I../include -c $< -o $@
$(B)/rt_shim.o: $(RT)/runtime/shim.c | $(B)
	$(CC) $(RTFLAGS) -c $< -o $@
$(B)/rt_gfx.o: $(RT)/runtime/gfx.c | $(B)
	$(CC) $(RTFLAGS) -c $< -o $@
$(B)/rt_platform.o: $(WS)/native/consumers/gba_direct/platform.c | $(B)
	$(CC) $(RTFLAGS) -c $< -o $@
$(B)/rt_audio.o: $(WS)/native/runtime_patch/audio.c | $(B)
	$(CC) $(RTFLAGS) -c $< -o $@
$(B)/rt_savedata.o: $(RT)/runtime/savedata.c | $(B)
	$(CC) $(RTFLAGS) -c $< -o $@

$(B)/psx_direct.elf: $(OWN_OBJS) $(RT_OBJS) $(GLUE_OBJS) $(CORE_OBJS)
	$(CC) $(BASEFLAGS) $(LDFLAGS) -Wl,-Map=$(B)/psx_direct.map -o $@ $(B)/main.o $(RT_OBJS) $(B)/psx_bridge.o $(B)/psx_saves.o \
	    $(B)/psx_audio_lp.o $(B)/psx_blit.o $(GLUE_OBJS) $(CORE_OBJS)

$(B)/psx_direct.bin: $(B)/psx_direct.elf
	$(OBJCOPY) -O binary $< $@
	@wc -c $@

.PHONY: all
