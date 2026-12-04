# LUAp0rt N64 consumer, DIRECT-LAUNCH (EXPERIMENTAL, Claude 2026-11-27; R1: n64_heap.c + the shim's allocator renamed; R2: n64_par.c, n64_thr.c, n64_prof.c; R3: n64_aq.c, n64_vsched.c, n64_present.c).
# Links the N64 console image from:
#   CORE  $(CORELIB): parallel-n64 (staged + patched by tools/n64_patch.py, built by tools/build_n64.sh with CONSOLE_CPU)
#   RT    the LUAp0rt runtime objects, exactly as the hardware-tested PS1 consumer builds them
#   GLUE  LuaPSX shimext.c (ctype/errno/strtoul/sscanf...) and inflate.c (the ROM database), unchanged
#   OWN   main.c, n64_glue.c, n64_blit.c, n64_audio.c, n64_saves.c, n64_dmem.c, n64_libc.c, n64_cut.c, n64_cut_lle.c
#   make BUILD=<dir> CORELIB=<libpn64.a> STAGE=<staged parallel-n64> V=<LuaPSX vendor copy>
CC      ?= gcc
OBJCOPY ?= objcopy
WS      := $(abspath ../../../..)
RT      := $(WS)/native/consumers/snes_lakesnes/LUAport_Reusable_Runtime_layer
INC     := $(WS)/native/include
V       ?= $(WS)/experimental/psx_n64/vendor/luapsx
BUILD   ?= /tmp/luaport_n64_build
B       := $(abspath $(BUILD))
LDS     ?= $(RT)/runtime/linker.ld

OLDC      = -std=gnu17 -Wno-error=implicit-function-declaration -Wno-error=incompatible-pointer-types -Wno-error=int-conversion
BASEFLAGS = $(OLDC) -Os -ffreestanding -fno-stack-protector -fno-builtin -fpie -mno-red-zone -fomit-frame-pointer \
            -fcf-protection=none -fno-exceptions -fno-unwind-tables -fno-asynchronous-unwind-tables -fno-strict-aliasing \
            -fvisibility=hidden -mssse3 -ffunction-sections -fdata-sections
PSXINC    = -I$(V)/src/libc -I$(V)/src -I$(V)/psx -I$(V)/psx/include
GLUEFLAGS = $(BASEFLAGS) $(PSXINC) -Wall -Wno-unused-function
RTFLAGS   = $(BASEFLAGS) -I$(RT)/runtime/libc -I$(RT)/runtime -I$(INC) -Wall -Wno-unused-function -DLUAPORT_SESSION_REUSE
COREINC   = -I$(STAGE)/mupen64plus-core/src -I$(STAGE)/mupen64plus-core/src/api \
            -I$(STAGE)/libretro-common/include
# n64_glue.c / n64_cut*.c see the core's headers (glibc + libretro), as the core objects do; n64_libc.c sees none
HOSTFLAGS = -std=gnu17 -Os -fpie -fno-stack-protector -mno-red-zone -fomit-frame-pointer -fcf-protection=none -fno-unwind-tables \
            -fno-asynchronous-unwind-tables -fno-strict-aliasing -fvisibility=hidden -mssse3 -ffunction-sections -fdata-sections \
            -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -DLUAPORT_N64 -Wall -Wno-unused-function
# M3 DEFAULT BEGIN
N64_M3_DEFAULT ?= 0
RTFLAGS   += -DN64_M3_DEFAULT=$(N64_M3_DEFAULT)
HOSTFLAGS += -DN64_M3_DEFAULT=$(N64_M3_DEFAULT)
# M3 DEFAULT END
LIBCFLAGS = -std=gnu17 -Os -fpie -fno-builtin -ffreestanding -fno-stack-protector -mno-red-zone -fomit-frame-pointer -fcf-protection=none \
            -fno-unwind-tables -fno-asynchronous-unwind-tables -fvisibility=hidden -msse4.1 -fno-math-errno -ffunction-sections \
            -fdata-sections -Wall -Wno-unused-function -Wno-builtin-declaration-mismatch
LDFLAGS   = -T $(LDS) -nostdlib -nostartfiles -static-pie -Wl,--build-id=none -Wl,-z,norelro -Wl,--gc-sections

OWN  = $(B)/main.o $(B)/n64_glue.o $(B)/n64_blit.o $(B)/n64_audio.o $(B)/n64_saves.o $(B)/n64_dmem.o $(B)/n64_libc.o \
       $(B)/n64_cut.o $(B)/n64_cut_lle_sr.o $(B)/n64_heap.o $(B)/n64_par.o $(B)/n64_thr.o $(B)/n64_prof.o \
       $(B)/n64_aq.o $(B)/n64_vsched.o $(B)/n64_present.o
# R2: the renderer's worker pool (n64_par.c, replacing the archive's parallel_al.o and with it rthreads/eventcount), its
# console thread primitives (n64_thr.c: libkernel scePthread*, TSC) and the timing record (n64_prof.c, through the wraps)
N64_AL_MAX_WORKERS ?= 4
# R3: the audio queue (n64_aq.c), presentation scheduling (n64_vsched.c) and its console operations (n64_present.c)
N64_RDP_LANES ?= 3
LANES     = -DN64_RDP_LANES=\"$(N64_RDP_LANES)\"
WMAX      = -DN64_AL_MAX_WORKERS=$(N64_AL_MAX_WORKERS)
PROFWRAP  = -Wl,--wrap=cxd4DoRspCycles -Wl,--wrap=cxd4InitiateRSP -Wl,--wrap=angrylionProcessRDPList -Wl,--wrap=angrylionUpdateScreen
# R1: this image's copy of the runtime shim is compiled with its allocator renamed (the shared source is unchanged; the
# other consumers build their own shim.o as before). n64_heap.c then provides malloc / free / calloc / realloc /
# posix_memalign for the whole N64 image, on one region that main.c takes from the shim's arena via rt_bump_malloc.
SHIM_N64  = -Dmalloc=rt_bump_malloc -Dcalloc=rt_bump_calloc -Dfree=rt_bump_free -Drealloc=rt_bump_realloc
RTO  = $(B)/rt_shim.o $(B)/rt_gfx.o $(B)/rt_platform.o $(B)/rt_audio.o $(B)/rt_savedata.o
GLUE = $(B)/glue_shimext.o $(B)/glue_inflate.o

all: $(B)/n64_direct.bin
$(B):
	mkdir -p $@

$(B)/main.o: main.c n64_glue.h n64_dmem.h n64_saves.h n64_heap.h n64_input.h n64_thr.h n64_prof.h n64_aq.h n64_vsched.h | $(B)
	$(CC) $(RTFLAGS) $(WMAX) $(LANES) -I. -c $< -o $@
$(B)/n64_aq.o: n64_aq.c n64_aq.h n64_thr.h | $(B)
	$(CC) $(HOSTFLAGS) -O2 $(WMAX) -c $< -o $@
$(B)/n64_vsched.o: n64_vsched.c n64_vsched.h | $(B)
	$(CC) $(HOSTFLAGS) -O2 -c $< -o $@
$(B)/n64_present.o: n64_present.c n64_vsched.h n64_thr.h | $(B)
	$(CC) $(RTFLAGS) $(WMAX) -I. -c $< -o $@
$(B)/n64_par.o: n64_par.c n64_thr.h | $(B)
	$(CC) $(HOSTFLAGS) -O2 $(WMAX) -c $< -o $@
$(B)/n64_thr.o: n64_thr.c n64_thr.h | $(B)
	$(CC) $(RTFLAGS) $(WMAX) -I. -c $< -o $@
$(B)/n64_prof.o: n64_prof.c n64_prof.h n64_thr.h | $(B)
	$(CC) $(HOSTFLAGS) $(COREINC) $(WMAX) -c $< -o $@
$(B)/n64_heap.o: n64_heap_mt.c n64_heap.c n64_heap.h | $(B)
	$(CC) $(LIBCFLAGS) -DN64H_CONSOLE -c $< -o $@
$(B)/n64_saves.o: n64_saves.c n64_saves.h | $(B)
	$(CC) $(RTFLAGS) -I. -c $< -o $@
$(B)/n64_dmem.o: n64_dmem.c n64_dmem.h | $(B)
	$(CC) $(RTFLAGS) -I. -c $< -o $@
$(B)/n64_audio.o: n64_audio.c | $(B)
	$(CC) $(HOSTFLAGS) -c $< -o $@
$(B)/n64_blit.o: n64_blit.c | $(B)
	$(CC) $(HOSTFLAGS) -c $< -o $@
$(B)/n64_glue.o: n64_glue.c n64_glue.h | $(B)
	$(CC) $(HOSTFLAGS) $(COREINC) -c $< -o $@
$(B)/n64_cut.o: n64_cut.c | $(B)
	$(CC) $(HOSTFLAGS) $(COREINC) -c $< -o $@
$(B)/n64_cut_lle_sr.o: n64_cut_lle_sr.c | $(B)
	$(CC) $(HOSTFLAGS) $(COREINC) -c $< -o $@
# ---- LUAp0rt V1_C5: SoftRDP (staged by tools/softrdp_patch.py at $(SRSTAGE)) and its glue ----
SROPT    ?= -O2
# -fwrapv: SoftRDP's fixed-point code overflows signed integers by design (UBSan, raster.c interpolate_attribute);
# wrapping is the intended (hardware) behaviour, so it is made defined. Output identical on the PC (same run hashes).
# V1_C5P: the four hottest pixel-path helpers stay forced inline (staged edit E7; +5.4 KB of code)
SRFLAGS   = $(HOSTFLAGS) $(SROPT) -fwrapv -DSR_ALWAYS_INLINE=inline '-DSR_HOT_INLINE=__attribute__((always_inline))inline' -I$(SRSTAGE)
# The blender divider table (32 KiB, const, independent of the scale) is linked once: the 2x core's name is an alias
# of the 1x table (build_n64_sr.sh proves the two compiled tables byte-identical). Saves 32 KiB of the 768 KiB slot.
SRO       = $(B)/n64_softrdp.o $(B)/sr_threads_luaport.o $(B)/sr_dispatch.o $(B)/sr_field_output.o \
            $(foreach f,sr rdp_commands rdp_memory framebuffer raster tmem primitive kernel blend_divider vi,$(B)/sr1_$(f).o) \
            $(foreach f,sr rdp_commands rdp_memory framebuffer raster tmem primitive kernel vi,$(B)/sr2_$(f).o)
SRLD      = -Wl,--defsym=stage_blend_divider_table_s2=stage_blend_divider_table_s1
$(B)/n64_softrdp.o: n64_softrdp.c | $(B)
	$(CC) $(SRFLAGS) $(COREINC) -c $< -o $@
$(B)/sr_threads_luaport.o: sr_threads_luaport.c n64_thr.h | $(B)
	$(CC) $(SRFLAGS) $(WMAX) -I. -c $< -o $@
$(B)/sr_dispatch.o: $(SRSTAGE)/core/sr_dispatch.c | $(B)
	$(CC) $(SRFLAGS) -c $< -o $@
$(B)/sr_field_output.o: $(SRSTAGE)/present/sr_field_output.c | $(B)
	$(CC) $(SRFLAGS) -c $< -o $@
$(B)/sr1_%.o: $(SRSTAGE)/core/%.c | $(B)
	$(CC) $(SRFLAGS) -DSOFTRDP_SCALE=1 -DSR_SCALE_SUFFIX=_s1 -include $(SRSTAGE)/core/sr_namespace.h -c $< -o $@
$(B)/sr2_%.o: $(SRSTAGE)/core/%.c | $(B)
	$(CC) $(SRFLAGS) -DSOFTRDP_SCALE=2 -DSR_SCALE_SUFFIX=_s2 -include $(SRSTAGE)/core/sr_namespace.h -c $< -o $@
$(B)/n64_libc.o: n64_libc.c | $(B)
	$(CC) $(LIBCFLAGS) -c $< -o $@
$(B)/rt_shim.o: $(RT)/runtime/shim.c | $(B)
	$(CC) $(RTFLAGS) $(SHIM_N64) -c $< -o $@
$(B)/rt_gfx.o: $(RT)/runtime/gfx.c | $(B)
	$(CC) $(RTFLAGS) -c $< -o $@
$(B)/rt_platform.o: $(WS)/native/consumers/gba_direct/platform.c | $(B)
	$(CC) $(RTFLAGS) -c $< -o $@
# V1_C7 D1: the staged audio.c (native/runtime_patch/audio.c + the port deadline meter), tools/d1_patch.py
D1AUDIO ?= $(WS)/native/runtime_patch/audio.c
$(B)/rt_audio.o: $(D1AUDIO) | $(B)
	$(CC) $(RTFLAGS) -c $< -o $@
$(B)/rt_savedata.o: $(RT)/runtime/savedata.c | $(B)
	$(CC) $(RTFLAGS) -c $< -o $@
$(B)/glue_shimext.o: $(V)/src/shimext.c | $(B)
	$(CC) $(GLUEFLAGS) -c $< -o $@
$(B)/glue_inflate.o: $(V)/src/inflate.c | $(B)
	$(CC) $(GLUEFLAGS) -c $< -o $@

$(B)/n64_direct.elf: $(OWN) $(SRO) $(RTO) $(GLUE) $(CORELIB)
	$(CC) $(BASEFLAGS) $(LDFLAGS) $(PROFWRAP) $(SRLD) -Wl,-Map=$(B)/n64_direct.map -o $@ $(OWN) $(SRO) $(RTO) $(GLUE) $(CORELIB) -lgcc
$(B)/n64_direct.bin: $(B)/n64_direct.elf
	$(OBJCOPY) -O binary $< $@
	@wc -c $@

.PHONY: all
