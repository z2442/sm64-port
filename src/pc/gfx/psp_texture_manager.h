/*
 * File: psp_texture_manager.h
 * Project: gfx
 * File Created: Friday, 7th August 2020 9:11:56 pm
 * Author: HaydenKow
 * -----
 * Copyright (c) 2020 Hayden Kowalchuk, Hayden Kowalchuk
 * License: BSD 3-clause "New" or "Revised" License, http://www.opensource.org/licenses/BSD-3-Clause
 */

#pragma once
#define TEX_ALIGNMENT (16)

/* 928 KB: VRAM (2 MB) now has 3 color buffers + z (1,088 KB), and this leaves 32 KB free */
#define TEXMAN_BUFFER_SIZE (928 * 1024)

struct PSP_Texture {
    unsigned char *location;
    int width, height;
    unsigned int type;
    unsigned int swizzled;
};

/* used for initialization */
int texman_inited(void);
void texman_reset(void *buf, unsigned int size);
void texman_set_buffer(void *buf, unsigned int size);

/* management funcs for clients
Steps:
1. create
2. reserve memory & upload by pointer OR upload_swizzle

note: texture will be bound
*/
unsigned int texman_create(void);
void texman_clear(void);
int gfx_vram_space_available(void);
/* Bytes still free in the texture store (what one more texture can take, alignment included). */
unsigned int texman_space_left(void);
/* Texture slots still free (texman_create). */
unsigned int texman_slots_left(void);
/* The size a texture really has in the store once gfx_scegu_upload_texture has made it a power of two each way (and shrunk it to
 * its 256x256 scratch buffer if it would not fit there), in bytes. gfx_pc.c uses it to make room BEFORE the upload. */
unsigned int texman_upload_bytes(int width, int height, unsigned int type);
/* The power-of-two size gfx_scegu_upload_texture uploads a width x height texture at (the same rule as texman_upload_bytes). */
void texman_upload_dims(int width, int height, unsigned int type, int *out_width, int *out_height);
unsigned char *texman_get_tex_data(unsigned int num);
struct PSP_Texture *texman_reserve_memory(int width, int height, unsigned int type);
void texman_upload_swizzle(int width, int height, unsigned int type, const void *buffer);
void texman_upload(int width, int height, unsigned int type, const void *buffer);
void texman_bind_tex(unsigned int num);
