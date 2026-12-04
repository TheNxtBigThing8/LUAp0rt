/* LUAp0rt PS1 consumer (EXPERIMENTAL): the only interface main.c has to the PCSX core (see psx_bridge.c). */
#ifndef PSX_BRIDGE_H
#define PSX_BRIDGE_H
#define PSXB_OK        0
#define PSXB_HLE       1      /* no BIOS found; the core's HLE BIOS is used */
#define PSXB_NO_BIOS  -1
int  psxb_configure(int allow_hle, char *bios_used, unsigned cap);
int  psxb_init(void);
int  psxb_load_disc(const char *path);
const char *psxb_disc_id(void);
void psxb_set_cards(const char *card1, const char *card2);
void psxb_run_frame(void);
int  psxb_region_pal(void);
void psxb_shutdown(void);
void psxb_cd_window(unsigned *reads, unsigned *lo, unsigned *hi);   /* HW1b: sectors read since the last call, LBA range */
/* LuaPSX src/psxglue.c + psx_audio_lp.c */
void psxglue_set_target(void *fb);
void psxglue_set_pad(int port, unsigned int ds_buttons);
void psxglue_set_sticks(int port, unsigned lx, unsigned ly, unsigned rx, unsigned ry);
int  psxglue_frame_drawn(void);
unsigned psxglue_frames(void);
void psxglue_video_geometry(int *w, int *h, int *bpp);
int  psxglue_take_dims_changed(void);
int  psx_lp_audio_flush(void);
unsigned psx_audio_queued(void);
#endif
