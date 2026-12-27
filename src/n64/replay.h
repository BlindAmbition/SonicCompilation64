#ifndef REPLAY_H
#define REPLAY_H
#ifdef TEST
void replay_init(void);
int replay_game(void);                          /* the game that the script is for; sets machine_frame */
u32 replay_step(u32 frame);
void replay_audio(const s16 *s, int n);
void replay_dump(u32 frame, void *fb);
void replay_check(u32 frame, const u16 *fb);
extern u32 check_every;
#endif
#endif
