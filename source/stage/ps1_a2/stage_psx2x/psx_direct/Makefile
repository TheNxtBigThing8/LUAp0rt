# LUAp0rt PS1 consumer, DIRECT-LAUNCH (EXPERIMENTAL). Nothing outside $(BUILD) is written; the workspace runtime and the
# LuaPSX vendor copy are read only.
#   make BUILD=<dir> [SPLASH_HELD=1]
# PSX2X CONSOLE (Claude 2026-11-27): copy of experimental/usb1/psx_direct (the hardware-tested ZOOM1 + USB1 PS1 consumer)
# with ONE renderer change: dfxvideo's gpulib_if is replaced by PCSX-ReARMed psx_gpu (gpu_neon, plain-C SIMD_BUILD path,
# libretro/pcsx_rearmed 5c79cf9c, the vendored gpulib's exact revision), and psxglue_open_plugins() is wrapped so the
# genuine 2x enhancement is switched on before the plugins open. V must name a LuaPSX copy that also holds
# psx/plugins/gpu_neon (tools/build_psx2x.sh stages it). GPU_OPT: optional -O level for the renderer files only.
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
  plugins/gpulib/vout_pl plugins/gpulib/prim frontend/plugin frontend/cspace
GPU_SRCS  = plugins/gpu_neon/psx_gpu_if plugins/gpu_neon/psx_gpu/psx_gpu_simd   # PSX2X: replaces plugins/dfxvideo/gpulib_if
GPUDEFS   = -DNEON_BUILD -DTEXTURE_CACHE_4BPP -DTEXTURE_CACHE_8BPP -DSIMD_BUILD    # as experimental/psx2x/tools/psx2x_pc.sh
GPU_OPT  ?=
GEN      ?= $(abspath ../gen)
PSX2X_TABLES ?= 1             # 1: the three render handler tables are built at plugin open (tools/psx2x_tables.py)
TBLDEFS   = $(if $(filter 1,$(PSX2X_TABLES)),-DPSX2X_RUNTIME_TABLES -I$(GEN),)
GLUE_SRCS = psxglue shimext setjmp inflate             # LuaPSX src/, unchanged
CORE_OBJS = $(addprefix $(B)/core/,$(addsuffix .o,$(CORE_SRCS)))
GPU_OBJS  = $(addprefix $(B)/core/,$(addsuffix .o,$(GPU_SRCS)))
GLUE_OBJS = $(addprefix $(B)/glue_,$(addsuffix .o,$(GLUE_SRCS)))
OWN_OBJS  = $(B)/main.o $(B)/psx_bridge.o $(B)/psx_saves.o $(B)/psx_audio_lp.o $(B)/psx_blit.o $(B)/psx2x_enh.o
RT_OBJS   = $(B)/rt_shim.o $(B)/rt_gfx.o $(B)/rt_platform.o $(B)/rt_audio.o $(B)/rt_savedata.o

all: $(B)/psx_direct.bin

$(B) $(B)/core:
	mkdir -p $@

$(B)/core/%.o: $(V)/psx/%.c
	@mkdir -p $(dir $@)
	$(CC) $(COREFLAGS) -c $< -o $@
$(B)/glue_%.o: $(V)/src/%.c | $(B)
	$(CC) $(GLUEFLAGS) -c $< -o $@
$(B)/core/plugins/gpu_neon/psx_gpu_if.o: $(V)/psx/plugins/gpu_neon/psx_gpu_if.c
	@mkdir -p $(dir $@)
	$(CC) $(COREFLAGS) $(GPUDEFS) $(TBLDEFS) $(GPU_OPT) -c $< -o $@
$(B)/core/plugins/gpu_neon/psx_gpu/psx_gpu_simd.o: $(V)/psx/plugins/gpu_neon/psx_gpu/psx_gpu_simd.c
	@mkdir -p $(dir $@)
	$(CC) $(COREFLAGS) -DSIMD_BUILD $(GPU_OPT) -c $< -o $@
$(B)/psx2x_enh.o: psx2x_enh.c | $(B)
	$(CC) $(COREFLAGS) $(if $(filter 1,$(PSX2X_TABLES)),-DPSX2X_RUNTIME_TABLES,) -c $< -o $@
# the preprocessed renderer unit (PSX2X_RUNTIME_TABLES unset): input of tools/psx2x_tables.py gen
pre: | $(B)
	$(CC) $(COREFLAGS) $(GPUDEFS) -E $(V)/psx/plugins/gpu_neon/psx_gpu_if.c -o $(B)/psx_gpu_if.i
$(B)/psx_bridge.o: psx_bridge.c psx_bridge.h | $(B)
	$(CC) $(COREFLAGS) -Dpsxglue_open_plugins=psx2x_open_plugins -I. -c $< -o $@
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

$(B)/psx_direct.elf: $(OWN_OBJS) $(RT_OBJS) $(GLUE_OBJS) $(CORE_OBJS) $(GPU_OBJS)
	$(CC) $(BASEFLAGS) $(LDFLAGS) -Wl,-Map=$(B)/psx_direct.map -o $@ $(B)/main.o $(RT_OBJS) $(B)/psx_bridge.o $(B)/psx_saves.o \
	    $(B)/psx_audio_lp.o $(B)/psx_blit.o $(B)/psx2x_enh.o $(GLUE_OBJS) $(CORE_OBJS) $(GPU_OBJS)

$(B)/psx_direct.bin: $(B)/psx_direct.elf
	$(OBJCOPY) -O binary $< $@
	@wc -c $@

.PHONY: all pre
