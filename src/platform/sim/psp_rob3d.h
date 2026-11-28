#ifndef ROLLING_ROB_PSP_ROB3D_H
#define ROLLING_ROB_PSP_ROB3D_H

#include <stdbool.h>
#include <stdint.h>

/* See psp_rob3d.c: the rendered look's Rob drawn live by the GE. */

/* Builds the model; `free_off` is a VRAM offset with 192 KB free for the
 * render target and its depth buffer. */
void psp_rob3d_init(void * vram_base, uint32_t free_off);

/* Where this frame's Rob goes (the art module's Rob drawer), or none. */
void psp_rob3d_set(float x, float y, float radius, float rotation);
void psp_rob3d_clear(void);

/* Inside an open GE list, after the frame's picture: Rob over it at
 * fb_off (a VRAM offset). Leaves the state psp_present() works with. */
void psp_rob3d_draw(uint32_t fb_off, int fb_stride, int screen_w, int screen_h);

#endif
