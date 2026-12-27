#ifndef RENDER_H
#define RENDER_H
#include "../types.h"
void render_reset(void);
u32 render_build(u32 fb_phys, u32 fb_width);         /* returns the width of the picture in use */
void render_send(const u64 *list, u32 bytes);           /* provided by the platform: a part of the drawing list is complete */
extern u32 render_cells;
#endif
