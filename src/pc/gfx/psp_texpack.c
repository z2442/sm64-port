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
 * cache miss in gfx_pc.c), its data is hashed and its name looked up. Its replacement, resized to a power-of-two multiple of the
 * original's size (at most 4 times, and at most PSP_TEXPACK_MAX texels each way), is kept in a RAM cache, so a texture that
 * comes back later (the GE's texture memory is cleared now and then) is not read again.
 *
 * Loading without stutter. On a Memory Stick, opening a file takes 10-13 ms (PPSSPP uses the times measured on a Pro Duo), and a
 * level asks for 100-200 textures as it starts. Loading them in the frame that first draws them froze the game for 1.5-2 s at
 * every new area the first time. So:
 *  - All the reading, decoding and resizing is done by a thread of its own (texpack_worker) with a lower priority than the game:
 *    it only runs while the game waits (for the vblank, for the GE), and while it waits for the Memory Stick the game runs. A
 *    texture whose replacement is not ready yet is drawn with the original N64 texture meanwhile, and is swapped for the
 *    replacement as soon as it is (gfx_pc.c: pack_pending). An open cannot be split across frames, so a time budget per frame in
 *    the game's thread could not do this: one open is most of a 16.7 ms frame.
 *  - When a pack is chosen, its folder is listed once, so a texture the pack does not have costs no open at all.
 *  - Every replacement, once decoded and resized, is also written to a disk cache in the pack's folder (psp_cache.idx, the list,
 *    and psp_cache.bin, the texels, as the GE uses them). From then on (also in later sessions) a replacement is read from
 *    there with one seek and one read, with no PNG to open or decode. An entry is used only while its PNG still has the same
 *    size and date, so a pack that is changed or updated is picked up by itself, and deleting the two files just rebuilds them.
 *    The texels of an entry are written before the entry itself, and each entry has a checksum, so an entry cut short (the
 *    console slept or was turned off during the write) is just not used. The pack stays plug and play: nothing has to be run
 *    on a computer (tools/psp/texpack_shrink.py is still there, optional).
 *
 * Memory: the RAM cache, the lists, the worker's stack and results, and the space to decode a PNG come from the PSP's free user
 * memory, not from the game's heap, and only while a pack is chosen (the worker's stack stays once it has been started). A PNG
 * bigger than PSP_TEXPACK_SRC_MAX each way is not used. Textures with a palette (CI) are not replaced.
 */
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include <stdlib.h>
#include <unistd.h>
#include <pspiofilemgr.h>
#include <pspsysmem.h>
#include <pspthreadman.h>
#include <pspgu.h>
#include "psp_texpack.h"

#define PSP_TEXPACK_DIR "texpacks"
#define PSP_TEXPACK_MAX 128          /* largest side of a replacement as uploaded */
#define PSP_TEXPACK_SRC_MAX 512      /* largest side of a PNG that is read */
#define PSP_TEXPACK_MAX_PACKS 16
#define PSP_TEXPACK_CACHE_BYTES (1024u * 1024u)   /* decoded replacements kept in RAM (freed all at once when it is full) */
#define PSP_TEXPACK_SCRATCH_BYTES (1536u * 1024u) /* to decode one PNG (only while it is being read) */
#define PSP_TEXPACK_CACHE_ENTRIES 512
#define PSP_TEXPACK_MAX_FILES 4096   /* PNGs listed in a pack (more are ignored) */
#define PSP_TEXPACK_DISK_ENTRIES 4096 /* entries of the disk cache */
#define PSP_TEXPACK_DISK_MAGIC 0x31435054u /* "TPC1" */
#define PSP_TEXPACK_JOBS 256         /* textures waiting for the worker */
#define PSP_TEXPACK_SLOTS 4          /* replacements the worker has made and the game has not taken yet */
#define PSP_TEXPACK_SLOT_BYTES (PSP_TEXPACK_MAX * PSP_TEXPACK_MAX * 4)
#define PSP_TEXPACK_WORKER_PRIO 0x30 /* below the game (0x20), the audio (0x1E/0x20) and every other thread of the port */
#define PSP_TEXPACK_WORKER_STACK (64 * 1024)
#define PSP_TEXPACK_TRIES 3          /* a texture that failed for lack of memory this many times is taken as missing */

/* psp_texnames.c (generated) */
extern const int gPspTexNameCount;
extern const uint32_t gPspTexNameHash[];
extern const uint32_t gPspTexNameOffset[];
extern const char gPspTexNames[];

/* ---- the space to decode a PNG: stb_image allocates from it, and it is given back when the PNG is done ---- */
static SceUID sScratchBlock = -1;
static uint8_t *sScratch;
static uint32_t sScratchUsed, sScratchLast;

static void *scratch_alloc(size_t n) {
    uint32_t *p;
    n = (n + 15u) & ~(size_t) 15u;
    if (sScratch == NULL || sScratchUsed + n + 16u > PSP_TEXPACK_SCRATCH_BYTES) {
        return NULL;
    }
    p = (uint32_t *) (sScratch + sScratchUsed);
    p[0] = (uint32_t) n; /* (its size, for realloc) */
    sScratchLast = sScratchUsed;
    sScratchUsed += (uint32_t) n + 16u;
    return (uint8_t *) p + 16;
}
static void *scratch_realloc(void *old, size_t n) {
    void *p;
    if (old != NULL && (uint8_t *) old - 16 == sScratch + sScratchLast) {
        /* the last block (stb_image grows the PNG's compressed data and its output this way): it grows in place, instead of
         * taking a new block every time and leaving the old ones behind (which ran out of space with bigger PNGs) */
        const size_t want = (n + 15u) & ~(size_t) 15u;
        if (sScratchLast + want + 16u > PSP_TEXPACK_SCRATCH_BYTES) {
            return NULL;
        }
        *(uint32_t *) ((uint8_t *) old - 16) = (uint32_t) want;
        sScratchUsed = sScratchLast + (uint32_t) want + 16u;
        return old;
    }
    p = scratch_alloc(n);
    if (p != NULL && old != NULL) {
        const uint32_t oldn = *(uint32_t *) ((uint8_t *) old - 16);
        memcpy(p, old, oldn < n ? oldn : n);
    }
    return p;
}
static void scratch_free(void *p) {
    if (p != NULL && (uint8_t *) p - 16 == sScratch + sScratchLast) {
        sScratchUsed = sScratchLast; /* (the last block can be given back now; the rest all at once after each PNG) */
        sScratchLast = (uint32_t) -1;
    }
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
static char sBase[160];   /* the game's folder, "ms0:/PSP/GAME/..." (see pack_dir) */
static char sPrefix[224]; /* "<base>/texpacks/<pack>/" or "<base>/texpacks/<pack>/gfx/" */
static char sPackDir[224]; /* "<base>/texpacks/<pack>/" (where the disk cache goes) */

/* What the game's thread has, and only it touches: the RAM cache and the state of each texture name. */
static SceUID sCacheBlock = -1;
static uint8_t *sCache;
static uint32_t sCacheUsed;
static struct { uint16_t name, w, h, ow, oh; uint8_t type; uint32_t offset; } sEntries[PSP_TEXPACK_CACHE_ENTRIES];
static int sEntryCount;
enum { TEX_UNKNOWN, TEX_QUEUED, TEX_READY, TEX_MISSING };
static uint8_t *sState; /* per texture name: TEX_*; the low bits of sState[gPspTexNameCount + name] count failed tries */
static unsigned int sGeneration; /* changes whenever a replacement becomes ready or the RAM cache starts over */

/* The PNGs the pack has (listed once when it is chosen), sorted by the hash of their name (only read while a pack is in use). */
struct PackFile {
    uint32_t name_hash; /* of the path inside the pack, lower case, without ".png" */
    uint32_t stamp;     /* size and date of the PNG: a disk cache entry is used only while they are the same */
};
static struct PackFile *sFiles;
static int sFileCount;

/* The disk cache: what psp_cache.idx holds, one entry per replacement, and psp_cache.bin, the texels. Used by the worker only
 * (and by the game's thread when a pack is chosen, while the worker is idle). */
struct DiskEntry {
    uint32_t magic;
    uint32_t name_hash, stamp;
    uint16_t ow, oh, w, h;
    uint32_t type;
    uint32_t offset, bytes; /* in psp_cache.bin */
    uint32_t check;         /* of the fields above: a half-written entry (the PSP turned off) is not used */
};
static struct DiskEntry *sDisk;
static int sDiskCount;
static SceUID sDiskIdx = -1, sDiskBin = -1;
static uint32_t sDiskBinSize;
static int sDiskOff;             /* the disk cache could not be used (read-only, full): only the RAM cache this session */
static volatile int sDiskReopen; /* set by the power callback: the files are opened again before they are used */
static volatile int sIoHold;     /* set by the power callback while the console goes to sleep: the worker starts no new read */

/* Between the game's thread and the worker. The game puts textures in sJobs (under sLock) and wakes the worker; the worker puts
 * what it made in a free slot and marks it full; the game takes full slots at the start of each frame (psp_texpack_frame). */
static struct { uint16_t name, ow, oh; } sJobs[PSP_TEXPACK_JOBS];
static int sJobHead, sJobTail; /* (empty when equal) */
static SceUID sLock = -1, sWorker = -1;
static volatile int sWorkerBusy;  /* the worker has a texture in hand (taken from sJobs, not in a slot yet) */
static volatile int sWorkerAbort; /* the pack is being changed: the worker drops what it has */
enum { RES_OK, RES_MISSING, RES_RETRY };
static struct {
    volatile int full;
    int result; /* RES_* */
    uint16_t name, ow, oh, w, h;
    unsigned int type;
    uint32_t bytes;
    uint8_t *texels;
} sSlots[PSP_TEXPACK_SLOTS];

static SceUID sListBlock = -1;

static uint32_t psp_texpack_hash(const uint8_t *p, uint32_t n) {
    uint32_t h = 2166136261u ^ n; /* FNV-1a, with the size mixed in (tools/psp/gen_texnames.py does the same) */
    uint32_t i;
    for (i = 0; i < n; i++) {
        h = (h ^ p[i]) * 16777619u;
    }
    return h;
}

/* FNV-1a of a path, in lower case (the Memory Stick's file names are not case-sensitive, nor were the opens before). */
static uint32_t name_hash_step(uint32_t h, const char *s) {
    for (; *s != '\0'; s++) {
        const char c = (*s >= 'A' && *s <= 'Z') ? (char) (*s + 32) : (*s == '\\' ? '/' : *s);
        h = (h ^ (uint8_t) c) * 16777619u;
    }
    return h;
}

static uint32_t disk_entry_check(const struct DiskEntry *d) {
    return psp_texpack_hash((const uint8_t *) d, (uint32_t) offsetof(struct DiskEntry, check));
}

/* The full path of the "texpacks" folder. The paths are made absolute because the worker is a thread of its own: the kernel's
 * current directory (what a relative sceIo path is relative to) is the game's folder only in the thread that started the game,
 * and can even be moved (psp_me.c changes it if the ME cannot start from the game's folder). The game's libc keeps the folder it
 * was started from (getcwd), as for every other file it opens. */
static const char *pack_dir(void) {
    if (sBase[0] == '\0') {
        if (getcwd(sBase, sizeof(sBase) - 16) != NULL && sBase[0] != '\0') {
            if (sBase[strlen(sBase) - 1] != '/') {
                strcat(sBase, "/");
            }
        } else {
            sBase[0] = '\0';
        }
        strcat(sBase, PSP_TEXPACK_DIR);
    }
    return sBase;
}

int psp_texpack_list(const char *const **names) {
    if (sPackCount < 0) {
        SceIoDirent ent;
        SceUID d = sceIoDopen(pack_dir());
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

static void disk_close(void) {
    if (sDiskIdx >= 0) {
        sceIoClose(sDiskIdx);
    }
    if (sDiskBin >= 0) {
        sceIoClose(sDiskBin);
    }
    sDiskIdx = sDiskBin = -1;
}

static void free_memory(void) {
    disk_close();
    if (sCacheBlock >= 0) {
        sceKernelFreePartitionMemory(sCacheBlock);
    }
    if (sListBlock >= 0) {
        sceKernelFreePartitionMemory(sListBlock);
    }
    sCacheBlock = sListBlock = -1;
    sCache = NULL;
    sFiles = NULL;
    sDisk = NULL;
    if (sState != NULL) {
        free(sState);
    }
    sState = NULL;
    sCacheUsed = 0;
    sEntryCount = 0;
    sFileCount = sDiskCount = 0;
    sDiskOff = 0;
    memset(sSlots, 0, sizeof(sSlots));
}

static void lock(void) {
    sceKernelWaitSema(sLock, 1, NULL);
}
static void unlock(void) {
    sceKernelSignalSema(sLock, 1);
}

/* Stops the worker's current texture and empties its queue (before the pack's memory is given back). */
static void worker_stop(void) {
    if (sWorker < 0) {
        return;
    }
    lock();
    sWorkerAbort = 1;
    sJobHead = sJobTail = 0;
    unlock();
    while (sWorkerBusy) {
        sceKernelDelayThread(1000); /* (at most one read or one PNG: the worker checks sWorkerAbort before it puts it in a slot) */
    }
}

static int texpack_worker(SceSize args, void *argp);

static int worker_start(void) {
    if (sWorker >= 0) {
        return 1;
    }
    if (sLock < 0) {
        sLock = sceKernelCreateSema("texpack_lock", 0, 1, 1, NULL);
    }
    sWorker = sceKernelCreateThread("sm64_texpack", texpack_worker, PSP_TEXPACK_WORKER_PRIO, PSP_TEXPACK_WORKER_STACK,
                                    PSP_THREAD_ATTR_USER, NULL);
    if (sLock < 0 || sWorker < 0 || sceKernelStartThread(sWorker, 0, NULL) < 0) {
        if (sWorker >= 0) {
            sceKernelDeleteThread(sWorker);
        }
        sWorker = -1;
        return 0;
    }
    return 1;
}

/* Lists the PNGs of the folder path (its name inside the pack starts with the hash h), and its folders, into sFiles. */
static void list_pngs(char *path, size_t len, uint32_t h, int depth) {
    SceIoDirent ent;
    SceUID d;
    if (depth > 8 || (d = sceIoDopen(path)) < 0) {
        return;
    }
    memset(&ent, 0, sizeof(ent));
    while (sceIoDread(d, &ent) > 0) {
        const size_t n = strlen(ent.d_name);
        if (ent.d_name[0] != '.' && len + n + 2 < 320) { /* (the size of the path buffer) */
            if (FIO_S_ISDIR(ent.d_stat.st_mode)) {
                memcpy(path + len, ent.d_name, n);
                path[len + n] = '/';
                path[len + n + 1] = '\0';
                list_pngs(path, len + n + 1, name_hash_step(name_hash_step(h, ent.d_name), "/"), depth + 1);
                path[len] = '\0';
            } else if (n > 4 && strcasecmp(ent.d_name + n - 4, ".png") == 0 && sFileCount < PSP_TEXPACK_MAX_FILES) {
                const ScePspDateTime *t = &ent.d_stat.sce_st_mtime;
                char base[256];
                memcpy(base, ent.d_name, n - 4);
                base[n - 4] = '\0';
                sFiles[sFileCount].name_hash = name_hash_step(h, base);
                sFiles[sFileCount].stamp = (uint32_t) ent.d_stat.st_size * 2654435761u
                    ^ ((uint32_t) t->year << 26 | (uint32_t) t->month << 22 | (uint32_t) t->day << 17 | (uint32_t) t->hour << 12
                       | (uint32_t) t->minute << 6 | (uint32_t) t->second);
                sFileCount++;
            }
        }
        memset(&ent, 0, sizeof(ent));
    }
    sceIoDclose(d);
}

static int cmp_files(const void *a, const void *b) {
    const uint32_t x = ((const struct PackFile *) a)->name_hash, y = ((const struct PackFile *) b)->name_hash;
    return x < y ? -1 : x > y;
}

static const struct PackFile *find_file(uint32_t name_hash) {
    int lo = 0, hi = sFileCount - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        if (sFiles[mid].name_hash == name_hash) {
            return &sFiles[mid];
        }
        if (sFiles[mid].name_hash < name_hash) lo = mid + 1;
        else hi = mid - 1;
    }
    return NULL;
}

/* Opens the disk cache (made if it is not there) and reads its list. */
static void disk_open(void) {
    char path[256];
    SceOff size;
    disk_close();
    sDiskReopen = 0;
    if (sDiskOff) {
        return;
    }
    snprintf(path, sizeof(path), "%spsp_cache.idx", sPackDir);
    sDiskIdx = sceIoOpen(path, PSP_O_RDWR | PSP_O_CREAT, 0777);
    snprintf(path, sizeof(path), "%spsp_cache.bin", sPackDir);
    sDiskBin = sceIoOpen(path, PSP_O_RDWR | PSP_O_CREAT, 0777);
    if (sDiskIdx < 0 || sDiskBin < 0) {
        disk_close();
        sDiskOff = 1; /* (a read-only Memory Stick, or no space for a file) */
        return;
    }
    size = sceIoLseek(sDiskBin, 0, PSP_SEEK_END);
    sDiskBinSize = size > 0 ? (uint32_t) size : 0;
    size = sceIoLseek(sDiskIdx, 0, PSP_SEEK_END);
    sDiskCount = 0;
    if (size >= (SceOff) sizeof(struct DiskEntry)) {
        int n = (int) (size / (SceOff) sizeof(struct DiskEntry)), i;
        if (n > PSP_TEXPACK_DISK_ENTRIES) {
            n = PSP_TEXPACK_DISK_ENTRIES;
        }
        sceIoLseek(sDiskIdx, 0, PSP_SEEK_SET);
        if (sceIoRead(sDiskIdx, sDisk, (SceSize) n * sizeof(struct DiskEntry)) == (int) (n * sizeof(struct DiskEntry))) {
            for (i = 0; i < n; i++) { /* only the whole, valid entries (the rest are skipped, and written again when needed) */
                const struct DiskEntry *d = &sDisk[i];
                if (d->magic == PSP_TEXPACK_DISK_MAGIC && d->check == disk_entry_check(d) && d->offset <= sDiskBinSize
                    && d->bytes <= sDiskBinSize - d->offset) {
                    sDisk[sDiskCount++] = *d;
                }
            }
        }
    }
    /* new entries go at the end of the list as it is on the Memory Stick (a broken tail is overwritten) */
    sceIoLseek(sDiskIdx, (SceOff) (size / (SceOff) sizeof(struct DiskEntry)) * (SceOff) sizeof(struct DiskEntry), PSP_SEEK_SET);
}

static void apply_results(void);

int psp_texpack_frame(void) {
    SceIoStat st;
    if (sChosen > 0) {
        apply_results();
    }
    if (!sChangePending) {
        return 0;
    }
    sChangePending = 0;
    if (sWanted == sChosen) {
        return 0;
    }
    worker_stop();
    free_memory();
    sChosen = sWanted;
    if (sChosen > 0) {
        snprintf(sPackDir, sizeof(sPackDir), "%s/%s/", pack_dir(), sPackNames[sChosen]);
        snprintf(sPrefix, sizeof(sPrefix), "%s/%s/gfx", pack_dir(), sPackNames[sChosen]);
        if (sceIoGetstat(sPrefix, &st) >= 0 && FIO_S_ISDIR(st.st_mode)) {
            strcat(sPrefix, "/");
        } else {
            strcpy(sPrefix, sPackDir);
        }
        sCacheBlock = sceKernelAllocPartitionMemory(2, "texpack", PSP_SMEM_Low, PSP_TEXPACK_CACHE_BYTES, NULL);
        sCache = (sCacheBlock >= 0) ? sceKernelGetBlockHeadAddr(sCacheBlock) : NULL;
        sListBlock = sceKernelAllocPartitionMemory(2, "texpack_list", PSP_SMEM_Low,
                                                   PSP_TEXPACK_MAX_FILES * sizeof(struct PackFile)
                                                       + PSP_TEXPACK_DISK_ENTRIES * sizeof(struct DiskEntry)
                                                       + PSP_TEXPACK_SLOTS * PSP_TEXPACK_SLOT_BYTES, NULL);
        if (sListBlock >= 0) {
            int i;
            uint8_t *slot;
            sFiles = sceKernelGetBlockHeadAddr(sListBlock);
            sDisk = (struct DiskEntry *) (sFiles + PSP_TEXPACK_MAX_FILES);
            slot = (uint8_t *) (sDisk + PSP_TEXPACK_DISK_ENTRIES);
            for (i = 0; i < PSP_TEXPACK_SLOTS; i++) {
                sSlots[i].texels = slot + i * PSP_TEXPACK_SLOT_BYTES;
            }
        }
        sState = calloc((size_t) gPspTexNameCount * 2, 1);
        if (sCache == NULL || sFiles == NULL || sState == NULL || !worker_start()) {
            free_memory();
            sChosen = 0; /* (no memory for it: the original textures) */
        } else {
            char path[320];
            strcpy(path, sPrefix);
            list_pngs(path, strlen(path), 2166136261u, 0);
            qsort(sFiles, (size_t) sFileCount, sizeof(sFiles[0]), cmp_files);
            disk_open();
            sWorkerAbort = 0; /* (the worker is idle: nothing of the old pack is left in it) */
        }
    }
    sGeneration++;
    return 1;
}

void psp_texpack_power_event(int suspending) {
    /* (only flags: the worker may be using the files right now; it starts no new read while the console goes to sleep, and opens
     * the files again after it wakes up instead of using the ones opened before) */
    if (suspending) {
        sIoHold = 1;
    } else {
        sDiskReopen = 1;
        sIoHold = 0;
    }
}

/* Resizes src (sw x sh RGBA) to dw x dh (dw <= sw, dh <= sh) by averaging the area each new texel covers, partial texels
 * included, weighted by alpha (so transparent texels do not darken the edges). Before, each new texel took whole source texels
 * only, so a 3x pack (96x96 for a 32x32 texture, made 64x64) took 1 and 2 texels in turn: uneven, a bit blurry one way and
 * sharp the other. */
static void shrink(const uint8_t *src, int sw, int sh, uint8_t *dst, int dw, int dh) {
    int x, y;
    for (y = 0; y < dh; y++) {
        const int fy0 = y * sh, fy1 = (y + 1) * sh; /* in units of 1/dh source texel */
        for (x = 0; x < dw; x++) {
            const int fx0 = x * sw, fx1 = (x + 1) * sw; /* in units of 1/dw source texel */
            uint64_t r = 0, g = 0, b = 0;
            uint32_t a = 0, wsum = 0;
            int yy, xx;
            for (yy = fy0 / dh; yy * dh < fy1; yy++) {
                const int oy = (((yy + 1) * dh < fy1) ? (yy + 1) * dh : fy1) - ((yy * dh > fy0) ? yy * dh : fy0);
                for (xx = fx0 / dw; xx * dw < fx1; xx++) {
                    const int ox = (((xx + 1) * dw < fx1) ? (xx + 1) * dw : fx1) - ((xx * dw > fx0) ? xx * dw : fx0);
                    const uint8_t *p = src + (yy * sw + xx) * 4;
                    const uint32_t w = (uint32_t) (ox * oy), wa = w * p[3];
                    r += (uint64_t) p[0] * wa;
                    g += (uint64_t) p[1] * wa;
                    b += (uint64_t) p[2] * wa;
                    a += wa;
                    wsum += w;
                }
            }
            {
                uint8_t *d = dst + (y * dw + x) * 4;
                d[0] = a ? (uint8_t) ((r + a / 2) / a) : 0;
                d[1] = a ? (uint8_t) ((g + a / 2) / a) : 0;
                d[2] = a ? (uint8_t) ((b + a / 2) / a) : 0;
                d[3] = wsum ? (uint8_t) ((a + wsum / 2) / wsum) : 0;
            }
        }
    }
}

/* Room for bytes more in the RAM cache (all of it starts over when it is full: what was uploaded to the GE stays there). */
static uint8_t *cache_take(uint32_t bytes) {
    if (bytes > PSP_TEXPACK_CACHE_BYTES) {
        return NULL;
    }
    if (sCacheUsed + bytes > PSP_TEXPACK_CACHE_BYTES || sEntryCount == PSP_TEXPACK_CACHE_ENTRIES) {
        int i;
        sCacheUsed = 0;
        sEntryCount = 0;
        for (i = 0; i < gPspTexNameCount; i++) {
            if (sState[i] == TEX_READY) {
                sState[i] = TEX_UNKNOWN; /* (read again from the disk cache when it comes back) */
            }
        }
        sGeneration++;
    }
    return sCache + sCacheUsed;
}

static void cache_add(int idx, uint32_t ow, uint32_t oh, uint32_t w, uint32_t h, unsigned int type, uint32_t bytes) {
    sEntries[sEntryCount].name = (uint16_t) idx;
    sEntries[sEntryCount].w = (uint16_t) w;
    sEntries[sEntryCount].h = (uint16_t) h;
    sEntries[sEntryCount].ow = (uint16_t) ow;
    sEntries[sEntryCount].oh = (uint16_t) oh;
    sEntries[sEntryCount].type = (uint8_t) type;
    sEntries[sEntryCount].offset = sCacheUsed;
    sCacheUsed += (bytes + 15u) & ~15u;
    sEntryCount++;
}

/* Takes what the worker made (at the start of a frame, in the game's thread). */
static void apply_results(void) {
    int i;
    for (i = 0; i < PSP_TEXPACK_SLOTS; i++) {
        if (sSlots[i].full) {
            const int idx = sSlots[i].name;
            uint8_t *dst;
            if (sSlots[i].result == RES_OK && (dst = cache_take(sSlots[i].bytes)) != NULL) {
                memcpy(dst, sSlots[i].texels, sSlots[i].bytes);
                cache_add(idx, sSlots[i].ow, sSlots[i].oh, sSlots[i].w, sSlots[i].h, sSlots[i].type, sSlots[i].bytes);
                sState[idx] = TEX_READY;
            } else if (sSlots[i].result == RES_MISSING || ++sState[gPspTexNameCount + idx] >= PSP_TEXPACK_TRIES) {
                sState[idx] = TEX_MISSING; /* (not asked again for this pack) */
            } else {
                sState[idx] = TEX_UNKNOWN; /* (no memory for it right now: asked again the next time it is drawn) */
            }
            sSlots[i].full = 0;
            sGeneration++;
        }
    }
}

/* ---- the worker's side ---- */

/* The replacement from the disk cache, if it has it for this PNG as it is now, into dst. Returns its size in bytes, or 0. */
static uint32_t load_from_disk(uint32_t ow, uint32_t oh, const struct PackFile *f, uint8_t *dst, uint16_t *w, uint16_t *h,
                               unsigned int *type) {
    int i;
    for (i = sDiskCount - 1; i >= 0; i--) { /* (the newest entry for a texture is the one that counts) */
        const struct DiskEntry *d = &sDisk[i];
        if (d->name_hash == f->name_hash && d->ow == ow && d->oh == oh) {
            if (d->stamp != f->stamp || d->bytes != d->w * d->h * (d->type == GU_PSM_8888 ? 4u : 2u)
                || d->bytes > PSP_TEXPACK_SLOT_BYTES || sDiskBin < 0) {
                return 0; /* (the PNG changed since: it is read again, and its new entry written) */
            }
            if (sceIoLseek(sDiskBin, (SceOff) d->offset, PSP_SEEK_SET) != (SceOff) d->offset
                || sceIoRead(sDiskBin, dst, d->bytes) != (int) d->bytes) {
                sDiskReopen = 1; /* (a read error: the files are opened again before the next texture; this one is read from its PNG) */
                return 0;
            }
            *w = d->w;
            *h = d->h;
            *type = d->type;
            return d->bytes;
        }
    }
    return 0;
}

/* Writes a new replacement into the disk cache (the texels first, then its entry: an entry is never written for texels that are
 * not all there). If the Memory Stick does not take it, the disk cache is left alone for the rest of the session. */
static void save_to_disk(const struct PackFile *f, uint32_t ow, uint32_t oh, uint32_t w, uint32_t h, unsigned int type,
                         const uint8_t *texels, uint32_t bytes) {
    struct DiskEntry d;
    if (sDiskOff || sDiskIdx < 0 || sDiskBin < 0 || sDiskCount >= PSP_TEXPACK_DISK_ENTRIES) {
        return;
    }
    d.magic = PSP_TEXPACK_DISK_MAGIC;
    d.name_hash = f->name_hash;
    d.stamp = f->stamp;
    d.ow = (uint16_t) ow;
    d.oh = (uint16_t) oh;
    d.w = (uint16_t) w;
    d.h = (uint16_t) h;
    d.type = type;
    d.offset = sDiskBinSize;
    d.bytes = bytes;
    d.check = disk_entry_check(&d);
    if (sceIoLseek(sDiskBin, (SceOff) sDiskBinSize, PSP_SEEK_SET) != (SceOff) sDiskBinSize
        || sceIoWrite(sDiskBin, texels, bytes) != (int) bytes
        || sceIoWrite(sDiskIdx, &d, sizeof(d)) != (int) sizeof(d)) {
        disk_close();
        sDiskOff = 1;
        return;
    }
    sDiskBinSize += bytes;
    sDisk[sDiskCount++] = d;
}

/* Makes the replacement for texture name number idx (ow x oh texels) into slot s: from the disk cache, or else from the pack's
 * PNG (read, decoded, resized and written to the disk cache). Returns RES_OK, RES_MISSING if the pack has no usable replacement
 * for it (it is not asked again), or RES_RETRY if it could not be read now (no memory for it at the moment: it is tried again the
 * next time the texture is drawn, instead of being taken as missing for the rest of the session). */
static int load_entry(int idx, uint32_t ow, uint32_t oh, int s) {
    char path[320];
    const struct PackFile *f;
    SceUID fd;
    SceOff size;
    uint8_t *file;
    stbi_uc *px;
    int w, h, comp, i, translucent = 0, k = 1, transient = 0;
    uint32_t bytes, tw, th;
    unsigned int type;
    uint8_t *dst = sSlots[s].texels;
    f = find_file(name_hash_step(2166136261u, gPspTexNames + gPspTexNameOffset[idx]));
    if (f == NULL) {
        return RES_MISSING; /* (not in the pack: no file is opened for it) */
    }
    if ((bytes = load_from_disk(ow, oh, f, dst, &sSlots[s].w, &sSlots[s].h, &sSlots[s].type)) != 0) {
        sSlots[s].bytes = bytes;
        return RES_OK;
    }
    snprintf(path, sizeof(path), "%s%s.png", sPrefix, gPspTexNames + gPspTexNameOffset[idx]);
    fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0) {
        return RES_RETRY; /* (it was listed: it may be there next time) */
    }
    sScratchBlock = sceKernelAllocPartitionMemory(2, "texpack_png", PSP_SMEM_Low, PSP_TEXPACK_SCRATCH_BYTES, NULL);
    if (sScratchBlock < 0) {
        sceIoClose(fd);
        return RES_RETRY;
    }
    sScratch = sceKernelGetBlockHeadAddr(sScratchBlock);
    sScratchUsed = 0;
    sScratchLast = (uint32_t) -1;
    px = NULL;
    size = sceIoLseek(fd, 0, PSP_SEEK_END);
    sceIoLseek(fd, 0, PSP_SEEK_SET);
    if (size > 0 && size < (SceOff) (PSP_TEXPACK_SCRATCH_BYTES / 2) && (file = scratch_alloc((size_t) size)) != NULL
        && sceIoRead(fd, file, (SceSize) size) == (int) size
        && stbi_info_from_memory(file, (int) size, &w, &h, &comp) && w <= PSP_TEXPACK_SRC_MAX && h <= PSP_TEXPACK_SRC_MAX) {
        px = stbi_load_from_memory(file, (int) size, &w, &h, &comp, 4);
        if (px == NULL && stbi_failure_reason() != NULL && strcmp(stbi_failure_reason(), "outofmem") == 0) {
            transient = 1;
        }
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
            transient = 1;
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
    type = translucent ? GU_PSM_8888 : GU_PSM_5551;
    bytes = tw * th * (translucent ? 4u : 2u);
    if (translucent) {
        memcpy(dst, px, bytes); /* RGBA in memory is the PSP's 8888 */
    } else {
        uint16_t *d16 = (uint16_t *) dst;
        for (i = 0; i < (int) (tw * th); i++) {
            const uint8_t *p = px + i * 4;
            d16[i] = (uint16_t) ((p[3] ? 0x8000 : 0) | ((p[2] >> 3) << 10) | ((p[1] >> 3) << 5) | (p[0] >> 3));
        }
    }
    sceKernelFreePartitionMemory(sScratchBlock);
    sScratchBlock = -1;
    sScratch = NULL;
    save_to_disk(f, ow, oh, tw, th, type, dst, bytes);
    sSlots[s].w = (uint16_t) tw;
    sSlots[s].h = (uint16_t) th;
    sSlots[s].type = type;
    sSlots[s].bytes = bytes;
    return RES_OK;
fail:
    sceKernelFreePartitionMemory(sScratchBlock);
    sScratchBlock = -1;
    sScratch = NULL;
    return transient ? RES_RETRY : RES_MISSING;
}

static int texpack_worker(SceSize args, void *argp) {
    (void) args;
    (void) argp;
    for (;;) {
        int idx, ow, oh, s;
        lock();
        if (sWorkerAbort || sJobHead == sJobTail) {
            sWorkerBusy = 0;
            unlock();
            sceKernelSleepThread(); /* (woken by psp_texpack_get when it queues a texture) */
            continue;
        }
        idx = sJobs[sJobHead].name;
        ow = sJobs[sJobHead].ow;
        oh = sJobs[sJobHead].oh;
        sJobHead = (sJobHead + 1) % PSP_TEXPACK_JOBS;
        sWorkerBusy = 1;
        unlock();
        for (;;) { /* a free slot (the game takes them at every frame), and the Memory Stick usable */
            for (s = 0; s < PSP_TEXPACK_SLOTS && sSlots[s].full; s++) {
            }
            if ((s < PSP_TEXPACK_SLOTS && !sIoHold) || sWorkerAbort) {
                break;
            }
            sceKernelDelayThread(4000);
        }
        if (!sWorkerAbort) {
            int result;
            if (sDiskReopen) {
                disk_open(); /* after a sleep / Pause Game, or a read error */
            }
            result = load_entry(idx, (uint32_t) ow, (uint32_t) oh, s);
            if (!sWorkerAbort) {
                sSlots[s].result = result;
                sSlots[s].name = (uint16_t) idx;
                sSlots[s].ow = (uint16_t) ow;
                sSlots[s].oh = (uint16_t) oh;
                sSlots[s].full = 1; /* (last: the game's thread takes the slot once this is set) */
            }
        }
        sWorkerBusy = 0;
    }
    return 0;
}

int psp_texpack_get(const uint8_t *addr, uint32_t size, uint32_t ow, uint32_t oh,
                    const uint8_t **buf, uint32_t *w, uint32_t *h, unsigned int *type, int *name) {
    uint32_t hash;
    int lo = 0, hi, idx = -1, e;
    if (sChosen == 0 || size == 0 || size > 8192 || ow == 0 || oh == 0 || (ow & (ow - 1)) || (oh & (oh - 1))) {
        return PSP_TEXPACK_NONE;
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
    if (idx < 0 || sState[idx] == TEX_MISSING) {
        return PSP_TEXPACK_NONE;
    }
    for (e = 0; e < sEntryCount; e++) {
        if (sEntries[e].name == idx && sEntries[e].ow == ow && sEntries[e].oh == oh) {
            *buf = sCache + sEntries[e].offset;
            *w = sEntries[e].w;
            *h = sEntries[e].h;
            *type = sEntries[e].type;
            return PSP_TEXPACK_READY;
        }
    }
    *name = idx;
    if (sState[idx] != TEX_QUEUED) {
        /* given to the worker; until it is ready the original is drawn (if the queue is full, it is asked again later) */
        lock();
        if ((sJobTail + 1) % PSP_TEXPACK_JOBS != sJobHead) {
            sJobs[sJobTail].name = (uint16_t) idx;
            sJobs[sJobTail].ow = (uint16_t) ow;
            sJobs[sJobTail].oh = (uint16_t) oh;
            sJobTail = (sJobTail + 1) % PSP_TEXPACK_JOBS;
            sState[idx] = TEX_QUEUED;
        }
        unlock();
        sceKernelWakeupThread(sWorker);
    }
    return PSP_TEXPACK_PENDING;
}

unsigned int psp_texpack_generation(void) {
    return sGeneration;
}

int psp_texpack_waiting(int name) {
    return sChosen > 0 && name >= 0 && name < gPspTexNameCount && sState[name] == TEX_QUEUED;
}
#endif
