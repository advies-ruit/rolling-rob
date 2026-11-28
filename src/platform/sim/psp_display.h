#ifndef ROLLING_ROB_PSP_DISPLAY_H
#define ROLLING_ROB_PSP_DISPLAY_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

/* See psp_display.c. The display LVGL draws into is the HUD layer only
 * (ARGB8888, transparent where there is no HUD); the game's canvas is shown
 * by psp_present(). */
lv_display_t * psp_display_create(int w, int h);

/* LVGL has flushed part of the HUD since the last psp_present(). */
bool psp_display_hud_dirty(void);

/* Shows `frame` (XRGB8888, the game's canvas) with the HUD over it, from the
 * next vertical blank. */
void psp_present(const lv_draw_buf_t * frame);

/* Frames presented so far (the fps counter). */
uint32_t psp_display_frames(void);

/* Sleeps until the next vertical blank: the PSP main loop's pace. */
void psp_wait_vblank(void);

/* Writes the frame on screen, HUD included, as a PPM (the L-trigger shot). */
void psp_display_save_ppm(const char * path);

/* Stops the GE, before the program ends. */
void psp_display_quit(void);

#endif
