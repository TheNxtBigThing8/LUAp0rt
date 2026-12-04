/* LUAp0rt PS1 consumer (EXPERIMENTAL): per-game memory cards (see psx_saves.c). */
#ifndef PSX_SAVES_H
#define PSX_SAVES_H
void psxs_make_id(const char *disc_id, const char *disc_path, char *out, unsigned cap);
int  psxs_prepare(const char *id);          /* before the core loads the cards                                   */
const char *psxs_card_path(int card);
int  psxs_settled(void);                    /* 1 = a card changed and has been stable since the previous call    */
int  psxs_persist(const char *why);
extern int psxs_persist_count, psxs_persist_fail;
#endif
