#ifdef TARGET_PSP
/*
 * Texture packs.
 *
 * The packs go in a folder "texpacks" next to the EBOOT, one folder each, and are chosen in Options > Graphics > Texture Pack
 * (like sm64coopdx's packs, which are also chosen in its menu). A pack is just the PNGs of a pack for the PC ports, as downloaded:
 * one PNG per replaced texture, named after it as in the decomp (actors/mario/mario_logo.rgba16.png), either right in the
 * pack's folder or in a "gfx" folder inside it:
 *
 *     PSP/GAME/SM64_US/texpacks/My Pack/gfx/actors/mario/mario_logo.rgba16.png
 *
 * On the PSP the game only knows a texture by its data, so the table made at build time (tools/psp/gen_texnames.py,
 * psp_texnames.c) gives the name of each texture by the hash of its data. When a texture is seen for the first time (a texture
 * cache miss in gfx_pc.c), its data is hashed, its name looked up and, if the pack has that PNG, it is read, decoded, resized
 * to a power-of-two multiple of the original's size (at most 4 times, and at most PSP_TEXPACK_MAX texels each way) and kept in a
 * RAM cache, so a texture that comes back later (the GE's texture memory is cleared now and then) is not read again. A texture
 * the pack does not have is remembered too, so the Memory Stick is asked only once for each one.
 *
 * Memory: the cache and the space to decode a PNG come from the PSP's free user memory, not from the game's heap, and only while
 * a pack is chosen. A PNG bigger than PSP_TEXPACK_SRC_MAX each way is not used (tools/psp/texpack_convert.py can shrink a pack
 * beforehand, which also makes it load faster). Textures with a palette (CI) are not replaced.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <pspiofilemgr.h>
#include <pspsysmem.h>
#include <pspgu.h>
#include "psp_texpack.h"

#define PSP_TEXPACK_DIR "texpacks"
#define PSP_TEXPACK_MAX 128          /* largest side of a replacement as uploaded */
#define PSP_TEXPACK_SRC_MAX 512      /* largest side of a PNG that is read */
#define PSP_TEXPACK_MAX_PACKS 16
#define PSP_TEXPACK_CACHE_BYTES (1024u * 1024u)   /* decoded replacements kept in RAM (freed all at once when it is full) */
#define PSP_TEXPACK_SCRATCH_BYTES (1536u * 1024u) /* to decode one PNG (only while it is being read) */
#define PSP_TEXPACK_CACHE_ENTRIES 512

/* psp_texnames.c (generated) */
extern const int gPspTexNameCount;
extern const uint32_t gPspTexNameHash[];
extern const uint32_t gPspTexNameOffset[];
extern const char gPspTexNames[];

/* ---- the space to decode a PNG: stb_image allocates from it, and it is given back when the PNG is done ---- */
static SceUID sScratchBlock = -1;
static uint8_t *sScratch;
static uint32_t sScratchUsed;

static void *scratch_alloc(size_t n) {
    uint32_t *p;
    n = (n + 15u) & ~(size_t) 15u;
    if (sScratch == NULL || sScratchUsed + n + 16u > PSP_TEXPACK_SCRATCH_BYTES) {
        return NULL;
    }
    p = (uint32_t *) (sScratch + sScratchUsed);
    p[0] = (uint32_t) n; /* (its size, for realloc) */
    sScratchUsed += (uint32_t) n + 16u;
    return (uint8_t *) p + 16;
}
static void *scratch_realloc(void *old, size_t n) {
    void *p = scratch_alloc(n);
    if (p != NULL && old != NULL) {
        const uint32_t oldn = *(uint32_t *) ((uint8_t *) old - 16);
        memcpy(p, old, oldn < n ? oldn : n);
    }
    return p;
}
static void scratch_free(void *p) {
    (void) p; /* (everything is given back at once after each PNG) */
}

#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_SIMD
#define STBI_MALLOC(n) scratch_alloc(n)
#define STBI_REALLOC(p, n) scratch_realloc(p, n)
#define STBI_FREE(p) scratch_free(p)
#define STB_IMAGE_IMPLEMENTATION
#include "stb/stb_image.h"

/* ---- the packs ---- */
static char sPackNames[PSP_TEXPACK_MAX_PACKS + 1][40];
static const char *sPackNamePtr[PSP_TEXPACK_MAX_PACKS + 1];
static int sPackCount = -1; /* -1: not looked for yet */
static int sChosen, sWanted, sChangePending;
static char sPrefix[96]; /* "texpacks/<pack>/" or "texpacks/<pack>/gfx/" */

static SceUID sCacheBlock = -1;
static uint8_t *sCache;
static uint32_t sCacheUsed;
static struct { uint16_t name, w, h; uint8_t type; uint32_t offset; } sEntries[PSP_TEXPACK_CACHE_ENTRIES];
static int sEntryCount;
static uint8_t *sMissing; /* one bit per texture name: the chosen pack does not have it */

static uint32_t psp_texpack_hash(const uint8_t *p, uint32_t n) {
    uint32_t h = 2166136261u ^ n; /* FNV-1a, with the size mixed in (tools/psp/gen_texnames.py does the same) */
    uint32_t i;
    for (i = 0; i < n; i++) {
        h = (h ^ p[i]) * 16777619u;
    }
    return h;
}

int psp_texpack_list(const char *const **names) {
    if (sPackCount < 0) {
        SceIoDirent ent;
        SceUID d = sceIoDopen(PSP_TEXPACK_DIR);
        sPackCount = 0;
        strcpy(sPackNames[0], "Off");
        if (d >= 0) {
            memset(&ent, 0, sizeof(ent));
            while (sPackCount < PSP_TEXPACK_MAX_PACKS && sceIoDread(d, &ent) > 0) {
                if (FIO_S_ISDIR(ent.d_stat.st_mode) && ent.d_name[0] != '.' && strlen(ent.d_name) < sizeof(sPackNames[0])) {
                    strcpy(sPackNames[++sPackCount], ent.d_name);
                }
                memset(&ent, 0, sizeof(ent));
            }
            sceIoDclose(d);
        }
        {
            int i;
            for (i = 0; i <= sPackCount; i++) {
                sPackNamePtr[i] = sPackNames[i];
            }
        }
    }
    *names = sPackNamePtr;
    return sPackCount + 1;
}

void psp_texpack_select(int index) {
    const char *const *n;
    if (index < 0 || index >= psp_texpack_list(&n)) {
        index = 0;
    }
    if (index != sWanted) {
        sWanted = index;
        sChangePending = 1;
    }
}

static void free_memory(void) {
    if (sCacheBlock >= 0) {
        sceKernelFreePartitionMemory(sCacheBlock);
    }
    sCacheBlock = -1;
    sCache = NULL;
    if (sMissing != NULL) {
        free(sMissing);
    }
    sMissing = NULL;
    sCacheUsed = 0;
    sEntryCount = 0;
}

int psp_texpack_frame(void) {
    SceIoStat st;
    if (!sChangePending) {
        return 0;
    }
    sChangePending = 0;
    if (sWanted == sChosen) {
        return 0;
    }
    free_memory();
    sChosen = sWanted;
    if (sChosen > 0) {
        snprintf(sPrefix, sizeof(sPrefix), PSP_TEXPACK_DIR "/%s/gfx", sPackNames[sChosen]);
        if (sceIoGetstat(sPrefix, &st) >= 0 && FIO_S_ISDIR(st.st_mode)) {
            strcat(sPrefix, "/");
        } else {
            snprintf(sPrefix, sizeof(sPrefix), PSP_TEXPACK_DIR "/%s/", sPackNames[sChosen]);
        }
        sCacheBlock = sceKernelAllocPartitionMemory(2, "texpack", PSP_SMEM_Low, PSP_TEXPACK_CACHE_BYTES, NULL);
        sCache = (sCacheBlock >= 0) ? sceKernelGetBlockHeadAddr(sCacheBlock) : NULL;
        sMissing = calloc((gPspTexNameCount + 7) / 8, 1);
        if (sCache == NULL || sMissing == NULL) {
            free_memory();
            sChosen = 0; /* (no memory for it: the original textures) */
        }
    }
    return 1;
}

/* Resizes src (sw x sh RGBA) to dw x dh by averaging the texels each new texel covers (dw <= sw, dh <= sh), in place into dst. */
static void shrink(const uint8_t *src, int sw, int sh, uint8_t *dst, int dw, int dh) {
    int x, y;
    for (y = 0; y < dh; y++) {
        const int y0 = y * sh / dh, y1 = (y + 1) * sh / dh;
        for (x = 0; x < dw; x++) {
            const int x0 = x * sw / dw, x1 = (x + 1) * sw / dw;
            uint32_t r = 0, g = 0, b = 0, a = 0, n = 0;
            int yy, xx;
            for (yy = y0; yy < y1; yy++) {
                const uint8_t *p = src + (yy * sw + x0) * 4;
                for (xx = x0; xx < x1; xx++, p += 4) {
                    r += p[0] * p[3]; /* (weighted by alpha, so transparent texels do not darken the edges) */
                    g += p[1] * p[3];
                    b += p[2] * p[3];
                    a += p[3];
                    n++;
                }
            }
            {
                uint8_t *d = dst + (y * dw + x) * 4;
                d[0] = a ? (uint8_t) (r / a) : 0;
                d[1] = a ? (uint8_t) (g / a) : 0;
                d[2] = a ? (uint8_t) (b / a) : 0;
                d[3] = (uint8_t) (a / n);
            }
        }
    }
}

/* Reads, decodes and resizes the pack's PNG for texture name number idx into the cache. Returns the entry or -1. */
static int load_entry(int idx, uint32_t ow, uint32_t oh) {
    char path[256];
    SceUID fd;
    SceOff size;
    uint8_t *file;
    stbi_uc *px;
    int w, h, comp, i, translucent = 0, k = 1;
    uint32_t bytes, tw, th;
    snprintf(path, sizeof(path), "%s%s.png", sPrefix, gPspTexNames + gPspTexNameOffset[idx]);
    if ((fd = sceIoOpen(path, PSP_O_RDONLY, 0)) < 0) {
        return -1;
    }
    sScratchBlock = sceKernelAllocPartitionMemory(2, "texpack_png", PSP_SMEM_Low, PSP_TEXPACK_SCRATCH_BYTES, NULL);
    if (sScratchBlock < 0) {
        sceIoClose(fd);
        return -1;
    }
    sScratch = sceKernelGetBlockHeadAddr(sScratchBlock);
    sScratchUsed = 0;
    px = NULL;
    size = sceIoLseek(fd, 0, PSP_SEEK_END);
    sceIoLseek(fd, 0, PSP_SEEK_SET);
    if (size > 0 && size < (SceOff) (PSP_TEXPACK_SCRATCH_BYTES / 2) && (file = scratch_alloc((size_t) size)) != NULL
        && sceIoRead(fd, file, (SceSize) size) == (int) size
        && stbi_info_from_memory(file, (int) size, &w, &h, &comp) && w <= PSP_TEXPACK_SRC_MAX && h <= PSP_TEXPACK_SRC_MAX) {
        px = stbi_load_from_memory(file, (int) size, &w, &h, &comp, 4);
    }
    sceIoClose(fd);
    if (px == NULL) {
        goto fail;
    }
    /* the biggest power-of-two multiple of the original (at most 4x) that the PNG and PSP_TEXPACK_MAX allow */
    while (k < 4 && ow * k * 2 <= PSP_TEXPACK_MAX && oh * k * 2 <= PSP_TEXPACK_MAX
           && (int) (ow * k * 2) <= w && (int) (oh * k * 2) <= h) {
        k *= 2;
    }
    tw = ow * k;
    th = oh * k;
    if ((int) tw > w || (int) th > h || tw > PSP_TEXPACK_MAX || th > PSP_TEXPACK_MAX) {
        goto fail; /* (smaller than the original, or the original is already too big) */
    }
    if ((int) tw != w || (int) th != h) {
        uint8_t *small = scratch_alloc(tw * th * 4);
        if (small == NULL) {
            goto fail;
        }
        shrink(px, w, h, small, (int) tw, (int) th);
        px = small;
    }
    for (i = 0; i < (int) (tw * th); i++) {
        const uint8_t a = px[i * 4 + 3];
        if (a != 0 && a != 255) {
            translucent = 1;
            break;
        }
    }
    bytes = (tw * th * (translucent ? 4u : 2u) + 15u) & ~15u;
    if (bytes > PSP_TEXPACK_CACHE_BYTES) {
        goto fail;
    }
    if (sCacheUsed + bytes > PSP_TEXPACK_CACHE_BYTES || sEntryCount == PSP_TEXPACK_CACHE_ENTRIES) {
        sCacheUsed = 0; /* full: start over (what was uploaded to the GE stays there) */
        sEntryCount = 0;
    }
    if (translucent) {
        memcpy(sCache + sCacheUsed, px, tw * th * 4); /* RGBA in memory is the PSP's 8888 */
    } else {
        uint16_t *d16 = (uint16_t *) (sCache + sCacheUsed);
        for (i = 0; i < (int) (tw * th); i++) {
            const uint8_t *s = px + i * 4;
            d16[i] = (uint16_t) ((s[3] ? 0x8000 : 0) | ((s[2] >> 3) << 10) | ((s[1] >> 3) << 5) | (s[0] >> 3));
        }
    }
    sceKernelFreePartitionMemory(sScratchBlock);
    sScratchBlock = -1;
    sScratch = NULL;
    sEntries[sEntryCount].name = (uint16_t) idx;
    sEntries[sEntryCount].w = (uint16_t) tw;
    sEntries[sEntryCount].h = (uint16_t) th;
    sEntries[sEntryCount].type = (uint8_t) (translucent ? GU_PSM_8888 : GU_PSM_5551);
    sEntries[sEntryCount].offset = sCacheUsed;
    sCacheUsed += bytes;
    return sEntryCount++;
fail:
    sceKernelFreePartitionMemory(sScratchBlock);
    sScratchBlock = -1;
    sScratch = NULL;
    return -1;
}

int psp_texpack_get(const uint8_t *addr, uint32_t size, uint32_t ow, uint32_t oh,
                    const uint8_t **buf, uint32_t *w, uint32_t *h, unsigned int *type) {
    uint32_t hash;
    int lo = 0, hi, idx = -1, e;
    if (sChosen == 0 || size == 0 || size > 8192 || ow == 0 || oh == 0 || (ow & (ow - 1)) || (oh & (oh - 1))) {
        return 0;
    }
    hash = psp_texpack_hash(addr, size);
    hi = gPspTexNameCount - 1;
    while (lo <= hi) { /* (the table is sorted by hash) */
        const int mid = (lo + hi) / 2;
        if (gPspTexNameHash[mid] == hash) {
            idx = mid;
            break;
        }
        if (gPspTexNameHash[mid] < hash) lo = mid + 1;
        else hi = mid - 1;
    }
    if (idx < 0 || (sMissing[idx >> 3] & (1 << (idx & 7)))) {
        return 0;
    }
    for (e = 0; e < sEntryCount; e++) {
        if (sEntries[e].name == idx && sEntries[e].w % ow == 0) {
            break;
        }
    }
    if (e == sEntryCount && (e = load_entry(idx, ow, oh)) < 0) {
        sMissing[idx >> 3] |= (uint8_t) (1 << (idx & 7)); /* (not asked again for this pack) */
        return 0;
    }
    *buf = sCache + sEntries[e].offset;
    *w = sEntries[e].w;
    *h = sEntries[e].h;
    *type = sEntries[e].type;
    return 1;
}
#endif
