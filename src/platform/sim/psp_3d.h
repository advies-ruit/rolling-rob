#ifndef ROLLING_ROB_PSP_3D_H
#define ROLLING_ROB_PSP_3D_H

#include <stdbool.h>
#include <stdint.h>

/*
 * The 3D prototype (2026-11-15): the game's world drawn by the GE in 3D with
 * the models of the three.js version (fable-test/src/render3d.js), rebuilt
 * in C. The game itself stays 2D and untouched: this is a renderer
 * (game_set_renderer) that only reads the view and the entity arrays.
 *
 * All ten themes have their own scenery, monsters, ground textures, sea,
 * light, fog and weather; particles and effects, contact shadows, the UFO
 * beam, the charge ring, the cut face's strata and the labels (FINISH,
 * JULIAN, CP1-5) as there.
 *
 * On with psp_3d.txt next to EBOOT.PBP: "share [ufo_full] [glow] [part]
 * [jump]" -- the share of the props drawn (0..1), 1 = the full saucer,
 * 0 = no glow pass, the share of the weather particles (default 0.5), and
 * for testing, Rob moved to that share of the track at each level start.
 * Or with SELECT after the rendered look (original -> painted -> rendered
 * -> 3D -> original).
 * Every ~2 s the log gets a line with triangles, draw calls and memory.
 */
void psp3d_init(void * vram_base, uint32_t depth_off); /* depth: 512 x 272 x 2 bytes of VRAM */
/* After the app has set up its renderers: on if psp_3d.txt said so. */
void psp3d_start(void);
/* Before the program ends: waits for a prebuild still running. */
void psp3d_quit(void);
bool psp3d_on(void);
void psp3d_set(bool on);
/* The canvas holds something else this frame (an app page): show it. */
void psp3d_canvas_used(void);
/* psp_present: whether this frame is ours, and drawing it into the open list. */
bool psp3d_frame(void);
void psp3d_draw(uint32_t fb_off, int fb_stride, int w, int h);

#endif
