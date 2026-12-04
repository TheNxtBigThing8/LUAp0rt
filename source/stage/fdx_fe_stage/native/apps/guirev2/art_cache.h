#ifndef GUIREV2_ART_CACHE_H
#define GUIREV2_ART_CACHE_H

/* REV3.11c: bounded, streaming artwork cache.
 *
 * Per-system packs (/temp0/luaport_art_<sys>.pak, from tools/luaport_sync.py)
 * can hold a whole library. Only their header, entry table and catalog are
 * read at startup; images are streamed ON DEMAND into a fixed number of
 * slots (direct memory) by a loader thread, LRU-evicted, never per frame on
 * the render thread. The render thread asks for an image; if it is not
 * resident it gets NULL (draws its placeholder) and the load is queued.
 *
 * Platform access goes through a small ops table so the module is testable
 * on the PC (tools/artc_harness.c) with libc + pthreads. */

#include "assets.h"

enum { ARTC_BX = 0, ARTC_SN = 1, ARTC_TT = 2, ARTC_HR = 3 };   /* HR = hero plate (pool 2) */
enum { ARTC_OFF = 0, ARTC_THREADED = 1, ARTC_SYNC = 2 };
#define ARTC_SYSTEMS 8

typedef struct {                   /* 256 bytes, matches luaport_sync.py CATALOG2_FMT */
    u64  key;
    char display[96];
    char region[16];
    char year[8];
    char developer[48];
    char publisher[48];
    char genre[24];
    u32  flags, system;
} artc_meta_t;

typedef struct {
    void *ctx;
    s32  (*open)(void *ctx, const char *path);                     /* fd or <0 */
    s64  (*pread)(void *ctx, s32 fd, void *buf, u64 len, u64 off); /* bytes or <0 */
    void (*close)(void *ctx, s32 fd);
    void (*sleep_us)(void *ctx, u32 us);
    int  (*thread)(void *ctx, void *(*entry)(void *), void *arg);  /* 0 on success */
} artc_ops_t;

/* slot_mem: slots * slot_bytes; table_mem: for headers/tables/catalogs */
int  artc_init(const artc_ops_t *ops, void *slot_mem, u32 slots, u32 slot_bytes, void *table_mem, u32 table_bytes);
/* optional second pool for large hero plates (ARTC_HR); call after artc_init */
int  artc_init_hero_pool(void *mem, u32 slots, u32 slot_bytes);
/* Returns catalog records, 0 if absent/invalid (logged). */
int  artc_open_system(int sys, const char *path);
/* C4R1: per-system index statistics (image entries indexed, entries ignored, catalog records). */
void artc_system_info(int sys, u32 *images, u32 *ignored, u32 *records);
/* C4R1: sanity cap on one pack's entry table (the real limit is the caller's table memory). */
#define ARTC_MAX_PACK_ENTRIES (1u << 20)
/* C6: packs with a "gameidx1" first entry keep their catalogue on the drive.
 * artc_resolve() looks one game up there and pins the result (found or not)
 * in a bounded resident table; artc_meta/has/get/prefetch/dominant then answer
 * from memory only. Call it ONLY off the render thread (boot, the library scan
 * resolver, loader-thread jobs); at most one pread per game. For other packs it
 * is a pure in-memory check. Returns 1 if the game has artwork or a record. */
int  artc_resolve(int sys, u64 key);
int  artc_system_indexed(int sys);
void artc_resident_info(u32 *keys, u32 *cap, u32 *bytes, u32 *disk_reads, u64 *disk_bytes);
u32  artc_table_used(void);
const artc_meta_t *artc_meta(int sys, u64 key);
int  artc_has(int sys, u64 key, int kind);
/* Resident image or NULL (then the load is queued). *ready_frame = frame the
 * slot became ready (for a fade-in). Marks the slot used this frame. */
const asset_img_t *artc_get(int sys, u64 key, int kind, u32 frame, u32 *ready_frame);
/* Queue a load without needing the image now (prefetch neighbours). */
void artc_prefetch(int sys, u64 key, int kind, u32 frame);
void artc_start(void);                 /* thread or SYNC fallback */
void artc_tick(void);                  /* SYNC mode: at most one load */
int  artc_mode(void);
void artc_stats(u32 *hits, u32 *misses, u32 *loads, u32 *evictions, u32 *resident);
void artc_stop(void);
/* Dominant colour of an image as a bright, saturated 0x00RRGGBB (0 if the
 * image is too dark/grey to decide). Quantised 4x4x4 histogram over a
 * subsample, saturation-weighted; cheap, pure, deterministic. */
u32  artc_dominant_color(const asset_img_t *im);
/* Dominant colour of a RESIDENT cached image (computed once when it loaded), 0 if not resident/undecided. */
u32  artc_dominant(int sys, u64 key, int kind);
/* Run fn(arg) once on the loader thread (between image loads). Returns 1 if
 * accepted (THREADED mode and no job pending); 0 -> run it yourself. */
int  artc_post_job(void (*fn)(void *), void *arg);
int  artc_job_done(void);              /* 1 once the posted job has finished (or none pending) */

#endif
