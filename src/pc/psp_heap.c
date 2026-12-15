/* The C library's heap (malloc, and the buffers of fopen/fgets) on the PSP.
 *
 * PSPSDK's own _sbrk takes the heap as a block of partition memory, sized from PSP_HEAP_SIZE_KB. Measured in PPSSPP, that block
 * came back INSIDE the game's own module (in the middle of its .data), so every malloc / stdio buffer (the config file is read
 * with fgets at start-up) wrote over game variables; with some memory layouts it overwrote gMarioState and the game crashed on the
 * title screen. The game barely uses malloc (stdio buffers and a few config strings), so the heap is a fixed arena inside the
 * module's own .bss instead: it cannot overlap anything, whatever the loader does. This _sbrk replaces PSPSDK's (libcglue). */
#ifdef TARGET_PSP

#include <errno.h>
#include <stddef.h>

/* 256 KB (it was 512 KB): the most measured in use was ~72 KB (texture pack loaded, every course and menu tested) */
#define PSP_HEAP_ARENA_SIZE (256 * 1024)

static char sPspHeapArena[PSP_HEAP_ARENA_SIZE] __attribute__((aligned(64)));
static size_t sPspHeapUsed;

/* newlib calls this with its malloc lock held, so it needs no lock of its own */
void *_sbrk(ptrdiff_t incr) {
    void *prev;
    if (incr < 0 ? (size_t) -incr > sPspHeapUsed : (size_t) incr > PSP_HEAP_ARENA_SIZE - sPspHeapUsed) {
        errno = ENOMEM;
        return (void *) -1;
    }
    prev = sPspHeapArena + sPspHeapUsed;
    sPspHeapUsed += incr;
    return prev;
}

#endif
