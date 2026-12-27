/* The screen of a paused game */
#ifndef PAUSE_H
#define PAUSE_H
enum { PAUSE_SONIC, PAUSE_BEAN };
void pause_load(void);
int pause_step(int game);                       /* once per picture, before it is drawn; how much is to be seen, 0: nothing */
void pause_draw(int width);                     /* over the finished picture */
int pause_shows(void);                          /* is it on the screen, and the game still paused? */
void pause_reset(void);                         /* another game: nothing is left of it */
#endif
