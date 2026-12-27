#ifndef INTRO_H
#define INTRO_H
void intro_run(void *scratch, u32 size);        /* logo, Sonic Team, title screen; returns when Start has been pressed and the picture is black */
void controls_run(void *scratch, u32 size, void (*behind)(void *fb));   /* the screen with the controls, over a picture that behind() draws */

/* provided by main.c: one field of the opening */
void *scene_begin(void);                        /* reads the pads, clears a frame buffer and makes it the target of rdpq */
void scene_end(void *fb);                       /* shows it, plays this field's sound, waits */
void accept_sound(void);                        /* the confirmation that comes with the port */
u32 load_file(void *dst, const char *name, u32 max);
#endif
