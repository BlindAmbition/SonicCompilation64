/* Mega Drive VDP state. Drawing is done elsewhere (render_soft.c on a PC,
 * render_rdp.c on the N64) from the per-frame list of raster segments. */
#ifndef VDP_H
#define VDP_H
#include "types.h"

#define VDP_MAXSEG 226

struct vdp_seg {                /* lines [y0,y1) were shown with this state */
	u16 y0, y1;
	u8 reg[24];
	u16 cram[64];
	u16 vsram[40];
	const u8 *sat;          /* sprite table as it was, or NULL: still the one in VRAM */
};

struct vdp_state {
	u8 reg[32];
	u16 cram[64];
	u16 vsram[40];
	u32 addr, code;
	u32 pending;            /* first half of a control word received */
	u32 fill;               /* DMA fill armed */
	u32 status;             /* sprite flags etc. */
	u32 seg_y;              /* first line of the open segment */
	u32 nseg;
	u32 active;             /* beam is inside the visible area */
};

extern struct vdp_state vdp;
extern u8 vdp_vram[0x10000];
extern u32 vdp_dirty[64];               /* one bit per 32 bytes of VRAM: written since the renderer last looked */
extern struct vdp_seg vdp_seg[VDP_MAXSEG];

void vdp_reset(void);
u32 vdp_status(void);
u32 vdp_hv(void);
void vdp_ctrl_w(u32 v);
void vdp_data_w(u32 v);
u32 vdp_data_r(void);
void vdp_frame_begin(void);
void vdp_frame_close(void);             /* called at line 224/240: closes the last segment */
static inline u32 vdp_sat(const u8 *reg) { return (reg[5] & (reg[12] & 1 ? 0x7E : 0x7F)) << 9; }
static inline u32 vdp_lines(void) { return vdp.reg[1] & 8 ? 240 : 224; }
static inline u32 vdp_width(void) { return vdp.reg[12] & 1 ? 320 : 256; }
#endif
