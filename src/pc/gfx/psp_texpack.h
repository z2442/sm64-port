#ifndef PSP_TEXPACK_H
#define PSP_TEXPACK_H

#include <stdint.h>

/* Texture packs on the PSP (see psp_texpack.c). */

/* The packs found (the folders inside "texpacks"), as the Texture Pack option shows them: names[0] is "Off". */
int psp_texpack_list(const char *const **names);
/* Chooses a pack (0: none). The textures already made are dropped at the start of the next frame (psp_texpack_frame). */
void psp_texpack_select(int index);
/* Called by the renderer at the start of each frame, before anything is drawn: takes the replacements read in the background
 * since the last frame, and applies a change of pack. Returns 1 if the
 * textures already made must be dropped. */
int psp_texpack_frame(void);
/* The replacement for the texture whose original N64 data is size bytes at addr (ow x oh texels), if the chosen pack has one.
 * PSP_TEXPACK_READY: its pixels (*buf, in the PSP layout of *type: GU_PSM_5551 or GU_PSM_8888) and size, a power-of-two multiple of
 * ow x oh. PSP_TEXPACK_PENDING: the pack has it (or may have it) but it is not ready yet: it is being read in the background, the
 * original is used meanwhile, and *name says which texture to ask psp_texpack_waiting about. PSP_TEXPACK_NONE: the original is
 * used. */
enum { PSP_TEXPACK_NONE, PSP_TEXPACK_READY, PSP_TEXPACK_PENDING };
int psp_texpack_get(const uint8_t *addr, uint32_t size, uint32_t ow, uint32_t oh,
                    const uint8_t **buf, uint32_t *w, uint32_t *h, unsigned int *type, int *name);
/* Changes whenever a pending replacement becomes ready (or will not come). Cheap: compared at every texture cache hit. */
unsigned int psp_texpack_generation(void);
/* 1 while the replacement of texture name (from psp_texpack_get) is still being read; 0 once it is ready, or will not come. */
int psp_texpack_waiting(int name);
/* Called by the power callback (pc_main.c): while the console goes to sleep (or the PSP Go's Pause Game) no new read is started,
 * and after it wakes up the pack's disk cache files are opened again instead of using the files opened before. */
void psp_texpack_power_event(int suspending);

#endif
