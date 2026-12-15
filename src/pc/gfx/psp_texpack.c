#ifdef TARGET_PSP
/*
 * Texture packs.
 *
 * The packs go in a folder "texpacks" next to the EBOOT, one folder each, and are chosen in Options > Texture Packs
 * (like sm64coopdx's packs, which are also chosen in its menu). A pack is just the PNGs of a pack for the PC ports, as downloaded:
 * one PNG per replaced texture, named after it as in the decomp (actors/mario/mario_logo.rgba16.png), either right in the
 * pack's folder or in a "gfx" folder inside it:
 *
 *     PSP/GAME/SM64_US/texpacks/My Pack/gfx/actors/mario/mario_logo.rgba16.png
 *
 * On the PSP the game only knows a texture by its data, so the table made at build time (tools/psp/gen_texnames.py,
 * psp_texnames.c) gives the name of each texture by the hash of its data. When a texture is seen for the first time (a texture
 * cache miss in gfx_pc.c), its data is hashed and its name looked up. Its replacement, resized to a power-of-two multiple of the
 * original's size (at most 4 times, at most PSP_TEXPACK_MAX texels each way and, when bigger than the original, at most
 * PSP_TEXPACK_MAX_TEXELS in all), is kept in a RAM cache, so a texture that comes back later (the GE's texture memory is cleared
 * now and then) is not read again. The PNG is read a row at a time and shrunk as it is read (png_stream), so any size of PNG
 * works (high resolution packs like SM64 Reloaded have 512x512 to 4096x4096 PNGs) in about 220 KB.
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
 * bigger than PSP_TEXPACK_SRC_MAX each way is not used. Textures with a palette (CI) are not replaced. A big PNG is slow to read
 * the first time (a 4096x4096 one takes seconds on a PSP: the original is drawn meanwhile), but only once: then it comes from the
 * disk cache.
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
#include <zlib.h>
#include "psp_texpack.h"

#define PSP_TEXPACK_DIR "texpacks"
#define PSP_TEXPACK_MAX 128          /* largest side of a replacement as uploaded */
#define PSP_TEXPACK_MAX_TEXELS 8192   /* a replacement bigger than its original has at most this many texels (64x64 for a 32x32 texture,
                                       * 128x64 for a 64x32 one): a level's replacements then fit in the RAM cache and the GE's memory */
#define PSP_TEXPACK_SRC_MAX 4096     /* largest side of a PNG that is read (read a row at a time: the size only costs time, once) */
#define PSP_TEXPACK_MAX_PACKS 16
#define PSP_TEXPACK_CACHE_MIN (1024u * 1024u)     /* decoded replacements kept in RAM (the oldest go first when it is full): at least this, */
#define PSP_TEXPACK_CACHE_MAX (2048u * 1024u)     /* up to this when the memory is free, */
#define PSP_TEXPACK_CACHE_RESERVE (2048u * 1024u) /* leaving this much free (a PNG being read takes up to 1.5 MB, see below) */
#define PSP_TEXPACK_SCRATCH_BYTES (512u * 1024u)  /* to read one PNG a row at a time (only while it is being read) */
#define PSP_TEXPACK_STBI_BYTES (1536u * 1024u)    /* to decode one interlaced PNG with stb_image (whole, up to 512x512) */
#define PSP_TEXPACK_CACHE_ENTRIES 512
#define PSP_TEXPACK_MAX_FILES 4096   /* PNGs listed in a pack (more are ignored) */
#define PSP_TEXPACK_DISK_ENTRIES 4096 /* entries of the disk cache */
#define PSP_TEXPACK_DISK_MAGIC 0x33435054u /* "TPC3" (an older cache, "TPC1" or "TPC2", was made with bigger replacements: thrown away) */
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
static uint32_t sScratchUsed, sScratchLast, sScratchSize;

static int scratch_begin(uint32_t size) {
    sScratchBlock = sceKernelAllocPartitionMemory(2, "texpack_png", PSP_SMEM_Low, size, NULL);
    if (sScratchBlock < 0) {
        sScratch = NULL;
        return 0;
    }
    sScratch = sceKernelGetBlockHeadAddr(sScratchBlock);
    sScratchSize = size;
    sScratchUsed = 0;
    sScratchLast = (uint32_t) -1;
    return 1;
}
static void scratch_end(void) {
    if (sScratchBlock >= 0) {
        sceKernelFreePartitionMemory(sScratchBlock);
    }
    sScratchBlock = -1;
    sScratch = NULL;
}

static void *scratch_alloc(size_t n) {
    uint32_t *p;
    n = (n + 15u) & ~(size_t) 15u;
    if (sScratch == NULL || sScratchUsed + n + 16u > sScratchSize) {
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
        if (sScratchLast + want + 16u > sScratchSize) {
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
static uint32_t sCacheBytes = PSP_TEXPACK_CACHE_MIN; /* the size of sCache (see psp_texpack_frame) */
static struct { uint16_t name, w, h, ow, oh; uint8_t type; uint32_t offset, size; } sEntries[PSP_TEXPACK_CACHE_ENTRIES];
static int sEntryCount, sEntHead; /* a ring: sEntryCount entries from sEntHead, the oldest (it is the first to go when room is needed) */
#define CACHE_ENT(i) sEntries[(sEntHead + (i)) % PSP_TEXPACK_CACHE_ENTRIES]
enum { TEX_UNKNOWN, TEX_QUEUED, TEX_READY, TEX_MISSING };
static uint8_t *sState; /* per texture name: TEX_*; the low bits of sState[gPspTexNameCount + name] count failed tries */
static unsigned int sGeneration; /* changes whenever a replacement becomes ready (or will not come) */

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
    sEntryCount = sEntHead = 0;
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
    if (sDiskIdx >= 0 && sDiskBin >= 0) {
        uint32_t magic = 0;
        if (sceIoRead(sDiskIdx, &magic, sizeof(magic)) == (int) sizeof(magic) && magic != PSP_TEXPACK_DISK_MAGIC) {
            /* a cache made by an older version, with bigger replacements than are made now: it is started again */
            disk_close();
            snprintf(path, sizeof(path), "%spsp_cache.idx", sPackDir);
            sDiskIdx = sceIoOpen(path, PSP_O_RDWR | PSP_O_CREAT | PSP_O_TRUNC, 0777);
            snprintf(path, sizeof(path), "%spsp_cache.bin", sPackDir);
            sDiskBin = sceIoOpen(path, PSP_O_RDWR | PSP_O_CREAT | PSP_O_TRUNC, 0777);
        }
    }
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
        {
            /* a whole level of a big pack (SM64 Reloaded) did not fit in 1 MB: the oldest replacements were dropped while they were
             * still on screen, the originals showed until they were read again, and round it went. What is free is used, up to 2 MB. */
            const SceSize freeMem = sceKernelMaxFreeMemSize();
            sCacheBytes = (freeMem > PSP_TEXPACK_CACHE_RESERVE + PSP_TEXPACK_CACHE_MIN) ? (uint32_t) (freeMem - PSP_TEXPACK_CACHE_RESERVE)
                                                                                         : PSP_TEXPACK_CACHE_MIN;
            sCacheBytes = (sCacheBytes > PSP_TEXPACK_CACHE_MAX) ? PSP_TEXPACK_CACHE_MAX : (sCacheBytes & ~0xFFFFu);
            sCacheBlock = sceKernelAllocPartitionMemory(2, "texpack", PSP_SMEM_Low, sCacheBytes, NULL);
            sCache = (sCacheBlock >= 0) ? sceKernelGetBlockHeadAddr(sCacheBlock) : NULL;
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

/* The RAM cache is a ring: new replacements go after the newest one, and when the end is reached they start again from the
 * beginning, dropping the oldest ones in their way (only those: what was uploaded to the GE stays there). Before, the whole cache
 * started over when it was full: every replacement became "not read" at once, so after the GE's texture memory was next cleared
 * the whole level went back to the original textures and was read again from the Memory Stick one by one, and with a pack whose
 * level needs more than the cache holds this went round and round (textures flickering between the pack and the originals, and
 * constant reads). */
static void cache_drop_oldest(void) {
    const int name = sEntries[sEntHead].name;
    int i;
    sEntHead = (sEntHead + 1) % PSP_TEXPACK_CACHE_ENTRIES;
    sEntryCount--;
    for (i = 0; i < sEntryCount; i++) {
        if (CACHE_ENT(i).name == name) {
            return; /* (it is still there at another size) */
        }
    }
    if (sState[name] == TEX_READY) {
        sState[name] = TEX_UNKNOWN; /* (read again from the disk cache when it comes back) */
    }
}

/* Room for bytes more in the RAM cache. */
static uint8_t *cache_take(uint32_t bytes) {
    bytes = (bytes + 15u) & ~15u;
    if (bytes > sCacheBytes) {
        return NULL;
    }
    if (sCacheUsed + bytes > sCacheBytes) {
        /* back to the start: what is left of the previous round (from here to the end) is the oldest, and goes now */
        while (sEntryCount > 0 && sEntries[sEntHead].offset >= sCacheUsed) {
            cache_drop_oldest();
        }
        sCacheUsed = 0;
    }
    /* the previous round's entries that are in the way (from the oldest), and the oldest one if the list is full */
    while (sEntryCount > 0 && (sEntryCount == PSP_TEXPACK_CACHE_ENTRIES
                               || (sEntries[sEntHead].offset >= sCacheUsed && sEntries[sEntHead].offset < sCacheUsed + bytes))) {
        cache_drop_oldest();
    }
    return sCache + sCacheUsed;
}

static void cache_add(int idx, uint32_t ow, uint32_t oh, uint32_t w, uint32_t h, unsigned int type, uint32_t bytes) {
    const int e = (sEntHead + sEntryCount) % PSP_TEXPACK_CACHE_ENTRIES;
    sEntries[e].name = (uint16_t) idx;
    sEntries[e].w = (uint16_t) w;
    sEntries[e].h = (uint16_t) h;
    sEntries[e].ow = (uint16_t) ow;
    sEntries[e].oh = (uint16_t) oh;
    sEntries[e].type = (uint8_t) type;
    sEntries[e].offset = sCacheUsed;
    sEntries[e].size = (bytes + 15u) & ~15u;
    sCacheUsed += sEntries[e].size;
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

/* ---- reading a PNG a row at a time (zlib) and shrinking it while it is read ----
 * stb_image needs the whole file, the whole inflated image and the whole RGBA result in memory at once: about 2.3 MB for one
 * 512x512 PNG, more than the 1.5 MB it had, so most textures of a high resolution pack (SM64 Reloaded's are 512x512 and bigger)
 * failed with "outofmem", were tried again 3 times (3 reads of a big file from the Memory Stick each, and a new texture slot for
 * the original every time) and were then left as the original. Here the PNG is read in small pieces and inflated one row at a
 * time into the area average of the size it is shrunk to, so a PNG of any size needs only about 220 KB. Interlaced PNGs (rare
 * in packs) still go through stb_image. */
#define PNG_INBUF (8 * 1024)

struct PngIn {
    SceUID fd;
    uint8_t *buf;
    int len, pos;
};

static int png_read(struct PngIn *in, uint8_t *dst, uint32_t n) {
    while (n > 0) {
        uint32_t c;
        if (in->pos >= in->len) {
            in->len = sceIoRead(in->fd, in->buf, PNG_INBUF);
            in->pos = 0;
            if (in->len <= 0) {
                return 0;
            }
        }
        c = (uint32_t) (in->len - in->pos);
        if (c > n) {
            c = n;
        }
        if (dst != NULL) {
            memcpy(dst, in->buf + in->pos, c);
            dst += c;
        }
        in->pos += (int) c;
        n -= c;
    }
    return 1;
}

static uint32_t png_be32(const uint8_t *p) {
    return ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16) | ((uint32_t) p[2] << 8) | p[3];
}

static voidpf png_zalloc(voidpf opaque, uInt items, uInt size) {
    (void) opaque;
    return scratch_alloc((size_t) items * size);
}
static void png_zfree(voidpf opaque, voidpf p) {
    (void) opaque;
    scratch_free(p);
}

/* The size a replacement is made at for an ow x oh texture from a w x h PNG: the biggest power-of-two multiple of the original
 * (at most 2x: the PSP's screen is 1.5 times the N64's, so 4x only cost memory, mostly in the HUD and the text) that the PNG has, at most PSP_TEXPACK_MAX each way and, when it is bigger than the original, at most
 * PSP_TEXPACK_MAX_TEXELS in all. Returns 0 when the PNG is smaller than the original or the original is already too big. */
static int pick_size(uint32_t ow, uint32_t oh, uint32_t w, uint32_t h, uint32_t *tw, uint32_t *th) {
    uint32_t k = 1;
    while (k < 2 && ow * k * 2 <= PSP_TEXPACK_MAX && oh * k * 2 <= PSP_TEXPACK_MAX && ow * k * 2 * oh * k * 2 <= PSP_TEXPACK_MAX_TEXELS
           && ow * k * 2 <= w && oh * k * 2 <= h) {
        k *= 2;
    }
    *tw = ow * k;
    *th = oh * k;
    return *tw <= w && *th <= h && *tw <= PSP_TEXPACK_MAX && *th <= PSP_TEXPACK_MAX;
}

/* PNG row filters (the row's first byte says which); prev is the row above (all zero for the first one) */
static int png_unfilter(uint8_t *cur, const uint8_t *prev, uint32_t n, uint32_t bpp) {
    uint8_t *c = cur + 1;
    const uint8_t *p = prev + 1;
    uint32_t i;
    switch (cur[0]) {
        case 0:
            break;
        case 1:
            for (i = bpp; i < n; i++) c[i] = (uint8_t) (c[i] + c[i - bpp]);
            break;
        case 2:
            for (i = 0; i < n; i++) c[i] = (uint8_t) (c[i] + p[i]);
            break;
        case 3:
            for (i = 0; i < n; i++) c[i] = (uint8_t) (c[i] + (((i >= bpp ? c[i - bpp] : 0) + p[i]) >> 1));
            break;
        case 4:
            for (i = 0; i < n; i++) {
                const int a = (i >= bpp) ? c[i - bpp] : 0, b = p[i], cc = (i >= bpp) ? p[i - bpp] : 0;
                const int pp = a + b - cc, pa = abs(pp - a), pb = abs(pp - b), pc = abs(pp - cc);
                c[i] = (uint8_t) (c[i] + ((pa <= pb && pa <= pc) ? a : (pb <= pc ? b : cc)));
            }
            break;
        default:
            return 0;
    }
    return 1;
}

struct PngFmt {
    uint32_t w, bd, ct;
    uint8_t pal[256][4];
    int trns;            /* a tRNS chunk for a grey or RGB image: that color is transparent */
    uint16_t tr, tg, tb; /* (at the PNG's bit depth) */
};

/* One unfiltered row (any color type and bit depth) as RGBA, 8 bits each. */
static void png_row_rgba(const struct PngFmt *f, const uint8_t *c, uint8_t *o) {
    uint32_t x;
    for (x = 0; x < f->w; x++, o += 4) {
        uint32_t v = 0;
        if (f->bd < 8) {
            v = (c[(x * f->bd) >> 3] >> (8 - f->bd - ((x * f->bd) & 7))) & ((1u << f->bd) - 1);
        }
        switch (f->ct) {
            case 0: /* grey */
                if (f->bd == 16) v = ((uint32_t) c[x * 2] << 8) | c[x * 2 + 1];
                else if (f->bd == 8) v = c[x];
                o[0] = o[1] = o[2] = (uint8_t) ((f->bd == 16) ? (v >> 8) : (v * 255 / ((1u << f->bd) - 1)));
                o[3] = (f->trns && v == f->tr) ? 0 : 255;
                break;
            case 2: /* RGB */
                if (f->bd == 16) {
                    const uint8_t *s = c + x * 6;
                    o[0] = s[0], o[1] = s[2], o[2] = s[4];
                    o[3] = (f->trns && (((uint32_t) s[0] << 8) | s[1]) == f->tr && (((uint32_t) s[2] << 8) | s[3]) == f->tg
                            && (((uint32_t) s[4] << 8) | s[5]) == f->tb) ? 0 : 255;
                } else {
                    const uint8_t *s = c + x * 3;
                    o[0] = s[0], o[1] = s[1], o[2] = s[2];
                    o[3] = (f->trns && s[0] == f->tr && s[1] == f->tg && s[2] == f->tb) ? 0 : 255;
                }
                break;
            case 3: /* palette */
                if (f->bd == 8) v = c[x];
                memcpy(o, f->pal[v], 4);
                break;
            case 4: /* grey + alpha */
                if (f->bd == 16) o[0] = o[1] = o[2] = c[x * 4], o[3] = c[x * 4 + 2];
                else o[0] = o[1] = o[2] = c[x * 2], o[3] = c[x * 2 + 1];
                break;
            default: /* RGBA */
                if (f->bd == 16) o[0] = c[x * 8], o[1] = c[x * 8 + 2], o[2] = c[x * 8 + 4], o[3] = c[x * 8 + 6];
                else memcpy(o, c + x * 4, 4);
                break;
        }
    }
}

/* Adds source row y (sw texels of RGBA) to the dw x dh average being built in acc (r, g, b weighted by alpha, and alpha): the
 * area each texel of the result covers, partial source texels included, as shrink() does for a whole image. */
static void png_shrink_row(const uint8_t *rgba, uint32_t y, uint32_t sw, uint32_t sh, uint32_t dw, uint32_t dh, float *row, float *acc) {
    uint32_t x, yy;
    for (x = 0; x < dw; x++) {
        const uint32_t fx0 = x * sw, fx1 = (x + 1) * sw; /* in units of 1/dw source texel */
        float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f;
        uint32_t xx;
        for (xx = fx0 / dw; xx * dw < fx1; xx++) {
            const uint32_t ox = (((xx + 1) * dw < fx1) ? (xx + 1) * dw : fx1) - ((xx * dw > fx0) ? xx * dw : fx0);
            const uint8_t *p = rgba + xx * 4;
            const float wa = (float) (ox * p[3]);
            r += p[0] * wa;
            g += p[1] * wa;
            b += p[2] * wa;
            a += wa;
        }
        row[x * 4] = r;
        row[x * 4 + 1] = g;
        row[x * 4 + 2] = b;
        row[x * 4 + 3] = a;
    }
    /* the result's rows this source row falls in (in units of 1/dh source row: it covers [y * dh, (y + 1) * dh)) */
    for (yy = (y * dh) / sh; yy < dh && yy * sh < (y + 1) * dh; yy++) {
        const uint32_t lo = (yy * sh > y * dh) ? yy * sh : y * dh, hi = ((yy + 1) * sh < (y + 1) * dh) ? (yy + 1) * sh : (y + 1) * dh;
        const float oy = (float) (hi - lo);
        float *d = acc + yy * dw * 4;
        for (x = 0; x < dw * 4; x++) {
            d[x] += row[x] * oy;
        }
    }
}

/* Reads the PNG open in in->fd into a tw x th RGBA image in scratch memory (*out), shrunk to the size pick_size chooses.
 * Returns RES_OK, RES_MISSING (not a PNG that can be used) or RES_RETRY (no memory now). *interlaced: an interlaced PNG,
 * left for stb_image. */
static int png_stream(struct PngIn *in, uint32_t ow, uint32_t oh, uint8_t **out, uint32_t *ptw, uint32_t *pth, int *interlaced) {
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    static struct PngFmt f; /* (only the worker uses it) */
    uint8_t hd[33], *cur, *prev, *rgba;
    uint32_t w, h, tw, th, ch, rowbytes, bpp, y = 0, have = 0, i;
    float *row, *acc;
    z_stream zs;
    int zinit = 0, res = RES_MISSING, ended = 0;

    *interlaced = 0;
    if (!png_read(in, hd, sizeof(hd)) || memcmp(hd, sig, 8) != 0 || png_be32(hd + 8) != 13 || memcmp(hd + 12, "IHDR", 4) != 0) {
        return RES_MISSING;
    }
    w = png_be32(hd + 16);
    h = png_be32(hd + 20);
    f.bd = hd[24];
    f.ct = hd[25];
    if (hd[28] != 0) {
        *interlaced = 1;
        return RES_MISSING;
    }
    switch (f.ct) {
        case 0: ch = 1; break;
        case 2: ch = 3; break;
        case 3: ch = 1; break;
        case 4: ch = 2; break;
        case 6: ch = 4; break;
        default: return RES_MISSING;
    }
    if (hd[26] != 0 || hd[27] != 0 || w == 0 || h == 0 || w > PSP_TEXPACK_SRC_MAX || h > PSP_TEXPACK_SRC_MAX
        || (f.bd != 1 && f.bd != 2 && f.bd != 4 && f.bd != 8 && f.bd != 16) || (f.ct == 3 && f.bd == 16)
        || (f.ct != 0 && f.ct != 3 && f.bd < 8) || !pick_size(ow, oh, w, h, &tw, &th)) {
        return RES_MISSING;
    }
    f.w = w;
    f.trns = 0;
    for (i = 0; i < 256; i++) {
        f.pal[i][0] = f.pal[i][1] = f.pal[i][2] = 0;
        f.pal[i][3] = 255;
    }
    rowbytes = (w * ch * f.bd + 7) / 8;
    bpp = (ch * f.bd + 7) / 8;
    cur = scratch_alloc(rowbytes + 1);
    prev = scratch_alloc(rowbytes + 1);
    rgba = scratch_alloc(w * 4);
    row = scratch_alloc(tw * 4 * sizeof(float));
    acc = scratch_alloc(tw * th * 4 * sizeof(float));
    *out = scratch_alloc(tw * th * 4);
    if (cur == NULL || prev == NULL || rgba == NULL || row == NULL || acc == NULL || *out == NULL) {
        return RES_RETRY;
    }
    memset(prev, 0, rowbytes + 1);
    memset(acc, 0, tw * th * 4 * sizeof(float));
    memset(&zs, 0, sizeof(zs));
    zs.zalloc = png_zalloc;
    zs.zfree = png_zfree;

    for (;;) {
        uint8_t ck[8];
        uint32_t len;
        if (!png_read(in, ck, 8)) {
            break;
        }
        len = png_be32(ck);
        if (memcmp(ck + 4, "IDAT", 4) == 0 && !ended) {
            if (!zinit) {
                if (inflateInit(&zs) != Z_OK) {
                    res = RES_RETRY;
                    break;
                }
                zinit = 1;
            }
            while (len > 0 && !ended) {
                uint32_t avail, used;
                if (in->pos >= in->len) {
                    in->len = sceIoRead(in->fd, in->buf, PNG_INBUF);
                    in->pos = 0;
                    if (in->len <= 0) {
                        break;
                    }
                }
                avail = (uint32_t) (in->len - in->pos);
                if (avail > len) {
                    avail = len;
                }
                zs.next_in = in->buf + in->pos;
                zs.avail_in = avail;
                while (zs.avail_in > 0 && !ended) {
                    int zr;
                    zs.next_out = cur + have;
                    zs.avail_out = rowbytes + 1 - have;
                    zr = inflate(&zs, Z_NO_FLUSH);
                    if (zr != Z_OK && zr != Z_STREAM_END && zr != Z_BUF_ERROR) {
                        ended = 2; /* (broken data) */
                        break;
                    }
                    have = rowbytes + 1 - zs.avail_out;
                    if (have == rowbytes + 1) {
                        uint8_t *t;
                        if (!png_unfilter(cur, prev, rowbytes, bpp)) {
                            ended = 2;
                            break;
                        }
                        png_row_rgba(&f, cur + 1, rgba);
                        png_shrink_row(rgba, y, w, h, tw, th, row, acc);
                        t = prev, prev = cur, cur = t;
                        have = 0;
                        if (++y == h) {
                            ended = 1;
                        }
                    }
                    if (zr == Z_STREAM_END) {
                        ended = ended ? ended : 2;
                    } else if (zr == Z_BUF_ERROR && zs.avail_in == 0) {
                        break;
                    }
                }
                used = avail - zs.avail_in;
                in->pos += (int) used;
                len -= used;
            }
            if (!png_read(in, NULL, len + 4)) { /* (the rest of the chunk and its CRC) */
                break;
            }
            if (ended) {
                break;
            }
        } else if (memcmp(ck + 4, "PLTE", 4) == 0 && len <= 768 && len % 3 == 0) {
            uint8_t p[768];
            if (!png_read(in, p, len + 0) || !png_read(in, NULL, 4)) {
                break;
            }
            for (i = 0; i < len / 3; i++) {
                f.pal[i][0] = p[i * 3], f.pal[i][1] = p[i * 3 + 1], f.pal[i][2] = p[i * 3 + 2];
            }
        } else if (memcmp(ck + 4, "tRNS", 4) == 0 && len <= 256) {
            uint8_t t[256];
            if (!png_read(in, t, len) || !png_read(in, NULL, 4)) {
                break;
            }
            if (f.ct == 3) {
                for (i = 0; i < len; i++) {
                    f.pal[i][3] = t[i];
                }
            } else if (f.ct == 0 && len >= 2) {
                f.trns = 1;
                f.tr = (uint16_t) ((t[0] << 8) | t[1]);
            } else if (f.ct == 2 && len >= 6) {
                f.trns = 1;
                f.tr = (uint16_t) ((t[0] << 8) | t[1]);
                f.tg = (uint16_t) ((t[2] << 8) | t[3]);
                f.tb = (uint16_t) ((t[4] << 8) | t[5]);
            }
        } else if (memcmp(ck + 4, "IEND", 4) == 0) {
            break;
        } else if (!png_read(in, NULL, len + 4)) {
            break;
        }
    }
    if (zinit) {
        inflateEnd(&zs);
    }
    if (y != h) {
        return res; /* (cut short or broken: RES_MISSING, or RES_RETRY when zlib had no memory) */
    }
    { /* the average of each texel of the result: r, g, b weighted by alpha; alpha over the whole area it covers */
        const float area = (float) w * (float) h;
        uint8_t *o = *out;
        for (i = 0; i < tw * th; i++, o += 4) {
            const float *a = acc + i * 4;
            if (a[3] > 0.0f) {
                const float r = a[0] / a[3] + 0.5f, g = a[1] / a[3] + 0.5f, b = a[2] / a[3] + 0.5f, al = a[3] / area + 0.5f;
                o[0] = (uint8_t) (r > 255.0f ? 255.0f : r);
                o[1] = (uint8_t) (g > 255.0f ? 255.0f : g);
                o[2] = (uint8_t) (b > 255.0f ? 255.0f : b);
                o[3] = (uint8_t) (al > 255.0f ? 255.0f : al);
            } else {
                o[0] = o[1] = o[2] = o[3] = 0;
            }
        }
    }
    *ptw = tw;
    *pth = th;
    return RES_OK;
}

/* An interlaced PNG, with stb_image (the whole file and image in memory: up to 512x512). */
static int png_stbi(SceUID fd, uint32_t ow, uint32_t oh, uint8_t **out, uint32_t *ptw, uint32_t *pth) {
    SceOff size;
    uint8_t *file;
    stbi_uc *px;
    int w, h, comp;
    if (!scratch_begin(PSP_TEXPACK_STBI_BYTES)) {
        return RES_RETRY;
    }
    size = sceIoLseek(fd, 0, PSP_SEEK_END);
    sceIoLseek(fd, 0, PSP_SEEK_SET);
    if (size <= 0 || size >= (SceOff) (PSP_TEXPACK_STBI_BYTES / 2) || (file = scratch_alloc((size_t) size)) == NULL
        || sceIoRead(fd, file, (SceSize) size) != (int) size || !stbi_info_from_memory(file, (int) size, &w, &h, &comp)
        || w > 512 || h > 512 || !pick_size(ow, oh, (uint32_t) w, (uint32_t) h, ptw, pth)) {
        return RES_MISSING;
    }
    px = stbi_load_from_memory(file, (int) size, &w, &h, &comp, 4);
    if (px == NULL) {
        return (stbi_failure_reason() != NULL && strcmp(stbi_failure_reason(), "outofmem") == 0) ? RES_RETRY : RES_MISSING;
    }
    if ((int) *ptw != w || (int) *pth != h) {
        uint8_t *small = scratch_alloc(*ptw * *pth * 4);
        if (small == NULL) {
            return RES_RETRY;
        }
        shrink(px, w, h, small, (int) *ptw, (int) *pth);
        px = small;
    }
    *out = px;
    return RES_OK;
}

/* Makes the replacement for texture name number idx (ow x oh texels) into slot s: from the disk cache, or else from the pack's
 * PNG (read, decoded, resized and written to the disk cache). Returns RES_OK, RES_MISSING if the pack has no usable replacement
 * for it (it is not asked again), or RES_RETRY if it could not be read now (no memory for it at the moment: it is tried again the
 * next time the texture is drawn, instead of being taken as missing for the rest of the session). */
static int load_entry(int idx, uint32_t ow, uint32_t oh, int s) {
    char path[320];
    const struct PackFile *f;
    struct PngIn in;
    uint8_t *px = NULL;
    int i, res, interlaced = 0, translucent;
    uint32_t bytes, tw = 0, th = 0, soft = 0;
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
    in.fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (in.fd < 0) {
        return RES_RETRY; /* (it was listed: it may be there next time) */
    }
    if (!scratch_begin(PSP_TEXPACK_SCRATCH_BYTES)) {
        sceIoClose(in.fd);
        return RES_RETRY;
    }
    in.len = in.pos = 0;
    in.buf = scratch_alloc(PNG_INBUF);
    res = (in.buf != NULL) ? png_stream(&in, ow, oh, &px, &tw, &th, &interlaced) : RES_RETRY;
    if (interlaced) {
        scratch_end();
        res = png_stbi(in.fd, ow, oh, &px, &tw, &th);
    }
    sceIoClose(in.fd);
    if (res != RES_OK) {
        scratch_end();
        return res;
    }
    /* see-through: 4444 when more than 1 texel in 32 is partly transparent (smoke, shadows, glass, the soft edges of leaves and
     * letters); otherwise 5551 (upscaled packs often have a few soft texels on edges that are hard on the N64). Both take 2 bytes a
     * texel: with 8888 for the see-through ones a level of SM64 Reloaded filled the GE's texture memory and the RAM cache, and
     * whenever something new was drawn (the pause menu, a new corner of the level) everything was made again and flickered.
     * 4444 is dithered (4x4 ordered) so smooth colors do not show bands. */
    for (i = 0; i < (int) (tw * th); i++) {
        const uint8_t a = px[i * 4 + 3];
        soft += (a >= 16 && a <= 239);
    }
    translucent = soft * 32 > tw * th;
    type = translucent ? GU_PSM_4444 : GU_PSM_5551;
    bytes = tw * th * 2u;
    if (translucent) {
        static const uint8_t bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
        uint16_t *d16 = (uint16_t *) dst;
        uint32_t x, y;
        for (y = 0; y < th; y++) {
            for (x = 0; x < tw; x++) {
                const uint8_t *p = px + (y * tw + x) * 4;
                const uint32_t d = bayer[(y & 3) * 4 + (x & 3)];
                const uint32_t r = (p[0] + d > 255 ? 255 : p[0] + d) >> 4, g = (p[1] + d > 255 ? 255 : p[1] + d) >> 4;
                const uint32_t b = (p[2] + d > 255 ? 255 : p[2] + d) >> 4, a = (p[3] + 8 > 255 ? 255 : p[3] + 8) >> 4;
                d16[y * tw + x] = (uint16_t) ((a << 12) | (b << 8) | (g << 4) | r);
            }
        }
    } else {
        uint16_t *d16 = (uint16_t *) dst;
        for (i = 0; i < (int) (tw * th); i++) {
            const uint8_t *p = px + i * 4;
            d16[i] = (uint16_t) ((p[3] >= 128 ? 0x8000 : 0) | ((p[2] >> 3) << 10) | ((p[1] >> 3) << 5) | (p[0] >> 3));
        }
    }
    scratch_end();
    save_to_disk(f, ow, oh, tw, th, type, dst, bytes);
    sSlots[s].w = (uint16_t) tw;
    sSlots[s].h = (uint16_t) th;
    sSlots[s].type = type;
    sSlots[s].bytes = bytes;
    return RES_OK;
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
        if (CACHE_ENT(e).name == idx && CACHE_ENT(e).ow == ow && CACHE_ENT(e).oh == oh) {
            *buf = sCache + CACHE_ENT(e).offset;
            *w = CACHE_ENT(e).w;
            *h = CACHE_ENT(e).h;
            *type = CACHE_ENT(e).type;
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
