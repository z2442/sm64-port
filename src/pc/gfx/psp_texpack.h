#ifndef PSP_TEXPACK_H
#define PSP_TEXPACK_H

#include <stdint.h>

/* Texture packs on the PSP (see psp_texpack.c). */

/* The packs found (the folders inside "texpacks"), as the Texture Pack option shows them: names[0] is "Off". */
int psp_texpack_list(const char *const **names);
/* Chooses a pack (0: none). The textures already made are dropped at the start of the next frame (psp_texpack_frame). */
void psp_texpack_select(int index);
/* Called by the renderer at the start of each frame, before anything is drawn: applies a change of pack. Returns 1 if the
 * textures already made must be dropped. */
int psp_texpack_frame(void);
/* The replacement for the texture whose original N64 data is size bytes at addr (ow x oh texels), if the chosen pack has one:
 * its pixels (*buf, in the PSP layout of *type: GU_PSM_5551 or GU_PSM_8888) and size, a power-of-two multiple of ow x oh.
 * Returns 0 when there is none (the original is used). */
int psp_texpack_get(const uint8_t *addr, uint32_t size, uint32_t ow, uint32_t oh,
                    const uint8_t **buf, uint32_t *w, uint32_t *h, unsigned int *type);

/* Called by the power callback (pc_main.c): after a sleep or the PSP Go's Pause Game, the pack's disk cache files are opened again
 * (at the start of the next frame) instead of using the files opened before. */
void psp_texpack_power_event(int suspending);

#endif
