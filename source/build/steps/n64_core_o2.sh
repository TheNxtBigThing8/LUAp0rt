# n64_core_o2: generated from the build's own commands (do not edit; see BUILDING.md)
jb
cd "@A@/stage/n64c/fdx/stageB_o2"
mkdir -p "@A@/stage/n64c/fdx/stageB_o2/mupen64plus-rsp-cxd4"
( cc  -DHAVE_LLE -DHAVE_THR_AL -MMD -DINLINE="inline" -fcommon -fcommon -O2 -DNDEBUG -fpie -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector -fcf-protection=none -mno-red-zone -fomit-frame-pointer -fvisibility=hidden -fno-strict-aliasing -mssse3 -std=gnu17 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -DLUAPORT_N64 -DARCH_MIN_SSE2 -DN64_AL_MAX_WORKERS=4 -I@A@/stage/n64c/fdx/stageB_o2/luaport_gen -D__LIBRETRO__ -DM64P_PLUGIN_API -DM64P_CORE_PROTOTYPES -I./mupen64plus-core/src -I./mupen64plus-core/src/api -I./mupen64plus-core/custom -I./mupen64plus-core/subprojects/md5 -I./include -I./mupen64plus-core/src/plugin/audio_libretro -I./libretro-common/include -I./libretro -I./libretro/glsym  -fpie  -fcommon   -c mupen64plus-rsp-cxd4/rsp.c -o mupen64plus-rsp-cxd4/rsp.o ) & jc
mkdir -p "@A@/stage/n64c/fdx/stageB_o2/mupen64plus-core/src/device/r4300"
( cc  -DHAVE_LLE -DHAVE_THR_AL -MMD -DINLINE="inline" -fcommon -fcommon -O2 -DNDEBUG -fpie -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector -fcf-protection=none -mno-red-zone -fomit-frame-pointer -fvisibility=hidden -fno-strict-aliasing -mssse3 -std=gnu17 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -DLUAPORT_N64 -DARCH_MIN_SSE2 -DN64_AL_MAX_WORKERS=4 -I@A@/stage/n64c/fdx/stageB_o2/luaport_gen -D__LIBRETRO__ -DM64P_PLUGIN_API -DM64P_CORE_PROTOTYPES -I./mupen64plus-core/src -I./mupen64plus-core/src/api -I./mupen64plus-core/custom -I./mupen64plus-core/subprojects/md5 -I./include -I./mupen64plus-core/src/plugin/audio_libretro -I./libretro-common/include -I./libretro -I./libretro/glsym  -fpie  -fcommon   -c mupen64plus-core/src/device/r4300/cached_interp.c -o mupen64plus-core/src/device/r4300/cached_interp.o ) & jc
( cc  -DHAVE_LLE -DHAVE_THR_AL -MMD -DINLINE="inline" -fcommon -fcommon -O2 -DNDEBUG -fpie -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector -fcf-protection=none -mno-red-zone -fomit-frame-pointer -fvisibility=hidden -fno-strict-aliasing -mssse3 -std=gnu17 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -DLUAPORT_N64 -DARCH_MIN_SSE2 -DN64_AL_MAX_WORKERS=4 -I@A@/stage/n64c/fdx/stageB_o2/luaport_gen -D__LIBRETRO__ -DM64P_PLUGIN_API -DM64P_CORE_PROTOTYPES -I./mupen64plus-core/src -I./mupen64plus-core/src/api -I./mupen64plus-core/custom -I./mupen64plus-core/subprojects/md5 -I./include -I./mupen64plus-core/src/plugin/audio_libretro -I./libretro-common/include -I./libretro -I./libretro/glsym  -fpie  -fcommon   -c mupen64plus-core/src/device/r4300/cp0.c -o mupen64plus-core/src/device/r4300/cp0.o ) & jc
( cc  -DHAVE_LLE -DHAVE_THR_AL -MMD -DINLINE="inline" -fcommon -fcommon -O2 -DNDEBUG -fpie -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector -fcf-protection=none -mno-red-zone -fomit-frame-pointer -fvisibility=hidden -fno-strict-aliasing -mssse3 -std=gnu17 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -DLUAPORT_N64 -DARCH_MIN_SSE2 -DN64_AL_MAX_WORKERS=4 -I@A@/stage/n64c/fdx/stageB_o2/luaport_gen -D__LIBRETRO__ -DM64P_PLUGIN_API -DM64P_CORE_PROTOTYPES -I./mupen64plus-core/src -I./mupen64plus-core/src/api -I./mupen64plus-core/custom -I./mupen64plus-core/subprojects/md5 -I./include -I./mupen64plus-core/src/plugin/audio_libretro -I./libretro-common/include -I./libretro -I./libretro/glsym  -fpie  -fcommon   -c mupen64plus-core/src/device/r4300/cp1.c -o mupen64plus-core/src/device/r4300/cp1.o ) & jc
( cc  -DHAVE_LLE -DHAVE_THR_AL -MMD -DINLINE="inline" -fcommon -fcommon -O2 -DNDEBUG -fpie -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector -fcf-protection=none -mno-red-zone -fomit-frame-pointer -fvisibility=hidden -fno-strict-aliasing -mssse3 -std=gnu17 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -DLUAPORT_N64 -DARCH_MIN_SSE2 -DN64_AL_MAX_WORKERS=4 -I@A@/stage/n64c/fdx/stageB_o2/luaport_gen -D__LIBRETRO__ -DM64P_PLUGIN_API -DM64P_CORE_PROTOTYPES -I./mupen64plus-core/src -I./mupen64plus-core/src/api -I./mupen64plus-core/custom -I./mupen64plus-core/subprojects/md5 -I./include -I./mupen64plus-core/src/plugin/audio_libretro -I./libretro-common/include -I./libretro -I./libretro/glsym  -fpie  -fcommon   -c mupen64plus-core/src/device/r4300/cp2.c -o mupen64plus-core/src/device/r4300/cp2.o ) & jc
( cc  -DHAVE_LLE -DHAVE_THR_AL -MMD -DINLINE="inline" -fcommon -fcommon -O2 -DNDEBUG -fpie -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector -fcf-protection=none -mno-red-zone -fomit-frame-pointer -fvisibility=hidden -fno-strict-aliasing -mssse3 -std=gnu17 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -DLUAPORT_N64 -DARCH_MIN_SSE2 -DN64_AL_MAX_WORKERS=4 -I@A@/stage/n64c/fdx/stageB_o2/luaport_gen -D__LIBRETRO__ -DM64P_PLUGIN_API -DM64P_CORE_PROTOTYPES -I./mupen64plus-core/src -I./mupen64plus-core/src/api -I./mupen64plus-core/custom -I./mupen64plus-core/subprojects/md5 -I./include -I./mupen64plus-core/src/plugin/audio_libretro -I./libretro-common/include -I./libretro -I./libretro/glsym  -fpie  -fcommon   -c mupen64plus-core/src/device/r4300/idec.c -o mupen64plus-core/src/device/r4300/idec.o ) & jc
( cc  -DHAVE_LLE -DHAVE_THR_AL -MMD -DINLINE="inline" -fcommon -fcommon -O2 -DNDEBUG -fpie -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector -fcf-protection=none -mno-red-zone -fomit-frame-pointer -fvisibility=hidden -fno-strict-aliasing -mssse3 -std=gnu17 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -DLUAPORT_N64 -DARCH_MIN_SSE2 -DN64_AL_MAX_WORKERS=4 -I@A@/stage/n64c/fdx/stageB_o2/luaport_gen -D__LIBRETRO__ -DM64P_PLUGIN_API -DM64P_CORE_PROTOTYPES -I./mupen64plus-core/src -I./mupen64plus-core/src/api -I./mupen64plus-core/custom -I./mupen64plus-core/subprojects/md5 -I./include -I./mupen64plus-core/src/plugin/audio_libretro -I./libretro-common/include -I./libretro -I./libretro/glsym  -fpie  -fcommon   -c mupen64plus-core/src/device/r4300/interrupt.c -o mupen64plus-core/src/device/r4300/interrupt.o ) & jc
( cc  -DHAVE_LLE -DHAVE_THR_AL -MMD -DINLINE="inline" -fcommon -fcommon -O2 -DNDEBUG -fpie -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector -fcf-protection=none -mno-red-zone -fomit-frame-pointer -fvisibility=hidden -fno-strict-aliasing -mssse3 -std=gnu17 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -DLUAPORT_N64 -DARCH_MIN_SSE2 -DN64_AL_MAX_WORKERS=4 -I@A@/stage/n64c/fdx/stageB_o2/luaport_gen -D__LIBRETRO__ -DM64P_PLUGIN_API -DM64P_CORE_PROTOTYPES -I./mupen64plus-core/src -I./mupen64plus-core/src/api -I./mupen64plus-core/custom -I./mupen64plus-core/subprojects/md5 -I./include -I./mupen64plus-core/src/plugin/audio_libretro -I./libretro-common/include -I./libretro -I./libretro/glsym  -fpie  -fcommon   -c mupen64plus-core/src/device/r4300/r4300_core.c -o mupen64plus-core/src/device/r4300/r4300_core.o ) & jc
( cc  -DHAVE_LLE -DHAVE_THR_AL -MMD -DINLINE="inline" -fcommon -fcommon -O2 -DNDEBUG -fpie -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector -fcf-protection=none -mno-red-zone -fomit-frame-pointer -fvisibility=hidden -fno-strict-aliasing -mssse3 -std=gnu17 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -DLUAPORT_N64 -DARCH_MIN_SSE2 -DN64_AL_MAX_WORKERS=4 -I@A@/stage/n64c/fdx/stageB_o2/luaport_gen -D__LIBRETRO__ -DM64P_PLUGIN_API -DM64P_CORE_PROTOTYPES -I./mupen64plus-core/src -I./mupen64plus-core/src/api -I./mupen64plus-core/custom -I./mupen64plus-core/subprojects/md5 -I./include -I./mupen64plus-core/src/plugin/audio_libretro -I./libretro-common/include -I./libretro -I./libretro/glsym  -fpie  -fcommon   -c mupen64plus-core/src/device/r4300/tlb.c -o mupen64plus-core/src/device/r4300/tlb.o ) & jc
jb
# the core archive: the members the link pulled; -O2 for the hot objects, -Os for the rest (the build's objs_mix.txt order)
cd "@A@/stage/n64c/fdx"
rm -f libpn64_sr.a
( ar rcs libpn64_sr.a \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./Graphics/plugins.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./libretro-common/compat/compat_strl.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./libretro-common/encodings/encoding_utf.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./libretro-common/encodings/encoding_xxh3.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./libretro-common/features/features_cpu.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./libretro-common/file/file_path.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./libretro-common/file/file_path_io.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./libretro-common/file/retro_dirent.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./libretro-common/streams/file_stream.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./libretro-common/string/rstrtod.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./libretro-common/time/rtime.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./libretro-common/vfs/vfs_implementation.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./libretro/libretro.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/api/callbacks.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/api/config.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/api/frontend.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/backends/clock_ctime_plus_delta.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/backends/file_storage.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/backends/plugins_compat/input_plugin_compat.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/aleck64/aleck64.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/cart/af_rtc.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/cart/cart.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/cart/cart_rom.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/cart/eeprom.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/cart/flashram.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/cart/is_viewer.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/cart/sram.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/controllers/game_controller.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/controllers/paks/biopak.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/controllers/paks/mempak.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/controllers/paks/rumblepak.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/controllers/paks/transferpak.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/controllers/vru_controller.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/dd/dd_controller.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/dd/dd_ipl_hle.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/dd/disk.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/device.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/device_memory_map.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/gb/gb_cart.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/gb/m64282fp.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/gb/mbc3_rtc.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/memory/m64p_memory.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/pif/bootrom_hle.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/pif/cic.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/pif/n64_cic_nus_6105.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/pif/pif.o \
    @A@/stage/n64c/fdx/stageB_o2/./mupen64plus-core/src/device/r4300/cached_interp.o \
    @A@/stage/n64c/fdx/stageB_o2/./mupen64plus-core/src/device/r4300/cp0.o \
    @A@/stage/n64c/fdx/stageB_o2/./mupen64plus-core/src/device/r4300/cp1.o \
    @A@/stage/n64c/fdx/stageB_o2/./mupen64plus-core/src/device/r4300/cp2.o \
    @A@/stage/n64c/fdx/stageB_o2/./mupen64plus-core/src/device/r4300/idec.o \
    @A@/stage/n64c/fdx/stageB_o2/./mupen64plus-core/src/device/r4300/interrupt.o \
    @A@/stage/n64c/fdx/stageB_o2/./mupen64plus-core/src/device/r4300/r4300_core.o \
    @A@/stage/n64c/fdx/stageB_o2/./mupen64plus-core/src/device/r4300/tlb.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/rcp/ai/ai_controller.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/rcp/mi/mi_controller.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/rcp/pi/pi_controller.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/rcp/rdp/fb.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/rcp/rdp/rdp_core.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/rcp/ri/ri_controller.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/rcp/rsp/rsp_core.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/rcp/si/si_controller.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/rcp/vi/vi_controller.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/device/rdram/rdram.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/main/cheat.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/main/eventloop.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/main/main.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/main/rom.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/main/savestates.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/main/util.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/plugin/audio_libretro/audio_backend_libretro.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/plugin/emulate_game_controller_via_libretro.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/src/plugin/plugin.o \
    @A@/stage/n64c/fdx/stageB/parallel-n64/./mupen64plus-core/subprojects/md5/md5.o \
    @A@/stage/n64c/fdx/stageB_o2/./mupen64plus-rsp-cxd4/rsp.o ) || fail 'n64: ar'
