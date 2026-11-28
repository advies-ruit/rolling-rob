#ifndef ROLLING_ROB_SFX_H
#define ROLLING_ROB_SFX_H

/*
 * Sound effects for the SDL builds (desktop, web, PSP): three/sfx.js in C.
 * Synthesised, no sample files: oscillators and filtered noise with
 * exponential envelopes and slides, as Web Audio does them there.
 *
 * The game is not changed for this: after every fixed game step
 * (game_set_step_hook) sfx_step() compares game_get_sfx_view() with the
 * step before and starts what changed -- jump, charged launch, landing,
 * bump, explosion, Julian's fire, checkpoint, UFO beam, fall, finish and
 * fireworks. The voices are mixed into music.c's audio callback.
 *
 * On/off is the game's (game_sfx_enabled(), saved with the times; S on the
 * desktop, "Sound effects" in the game's menu). ROLLING_ROB_SFX=0: none.
 */

#include <stdbool.h>

/* music.c, once its device is open: the output rate. */
void sfx_init(int rate);
/* music.c's audio callback: adds the effects into `out` (stereo float). */
void sfx_mix(float * out, int frames);
/* Whether the effects want the audio device even without music. */
bool sfx_wanted(void);

#endif /* ROLLING_ROB_SFX_H */
