#ifndef ROLLING_ROB_PSP_ART_H
#define ROLLING_ROB_PSP_ART_H

#include "art.h"

/* See psp_art.c: the art scene drawn by the GE, inside psp_present's open
 * list, in three steps around the canvas and the rendered Rob. */
void psp_art_init(void);
void psp_art_draw_back(const rr_art_scene_t * s);    /* background, trees, ground, decorations */
void psp_art_draw_figures(const rr_art_scene_t * s); /* after the canvas */
void psp_art_draw_front(const rr_art_scene_t * s);   /* after Rob: lights, text */

#endif
