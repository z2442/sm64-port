#if defined(TARGET_PSP)

#include "psp_me.h"
#include "psp_powerlog.h"
#include "fs_utils.h"

#include <me-core-mapper/me-core.h>
#include <me-core-mapper/kernel/kcall.h>
#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <psputils.h>
#include <stdint.h>

#include "audio/audio_psp.h"
#include "gfx/gfx_screen_config.h"

#define PSP_ME_READY_TIMEOUT_US 250000
#define PSP_ME_POLL_US 100
#define PSP_ME_JOB_TIMEOUT_US 100000   /* maximum blocking wait for a job; after that the ME is considered "busy" and it carries on without waiting */
#define PSP_ME_STUCK_DEAD_US 3000000   /* if it does not finish within 3 s, it is restarted and the audio moves to the CPU until the ME passes the trial again */
#define PSP_ME_PROBE_ITERS 100000      /* trial job: ~1 ms of plain integer work on a healthy ME */
#define PSP_ME_PROBE_OK_US 30000       /* a trial counts as passed if it is seen finished within this (includes the polling delay) */
#define PSP_ME_PROBE_PASSES 3          /* consecutive passed trials before the audio is given to the ME */
#define PSP_ME_PROGRESS_ENTERED 0x10
#define PSP_ME_PROGRESS_BOOT_RELEASED 0x20
#define PSP_ME_PROGRESS_READY 0x100

enum PspMeState {
    PSP_ME_STATE_STOPPED,
    PSP_ME_STATE_BOOTING,
    PSP_ME_STATE_IDLE,
    PSP_ME_STATE_GENERATE_AUDIO,
    PSP_ME_STATE_STOP,
    PSP_ME_STATE_HALTED,
    PSP_ME_STATE_FAULT,
};

enum PspMeSharedIndex {
    PSP_ME_SHARED_STATE,
    PSP_ME_SHARED_PROGRESS,
    PSP_ME_SHARED_AUDIO_OUTPUT,
    PSP_ME_SHARED_JOB_COUNT,
    PSP_ME_SHARED_JOB_FRAMES, /* PSP_ME_JOB_MAX entries */
    PSP_ME_SHARED_COUNT = PSP_ME_SHARED_JOB_FRAMES + PSP_ME_JOB_MAX,
};

static volatile uint32_t sPspMeSharedStorage[PSP_ME_SHARED_COUNT]
    __attribute__((aligned(64), section(".uncached")));

#define sPspMeShared                                                                  \
    ((volatile uint32_t *)(UNCACHED_USER_MASK | (uintptr_t)sPspMeSharedStorage))
#define sPspMeState sPspMeShared[PSP_ME_SHARED_STATE]
#define sPspMeProgress sPspMeShared[PSP_ME_SHARED_PROGRESS]
#define sPspMeAudioOutput sPspMeShared[PSP_ME_SHARED_AUDIO_OUTPUT]
#define sPspMeJobCount sPspMeShared[PSP_ME_SHARED_JOB_COUNT]
#define sPspMeJobFrames(i_) sPspMeShared[PSP_ME_SHARED_JOB_FRAMES + (i_)]

unsigned int gPspMePolls, gPspMeUs, gPspMeBlocks, gPspMeWaits; /* log diagnostic: polls, time the main thread waited for the ME, audio blocks sent to the ME and times it had to wait */
static bool sPspMeBootStarted;
static int sPspMeBootResult = -1;
static bool sPspMeInitialized;
static volatile bool sPspMeSuspended; /* the console is suspending (or already suspended): no more jobs are sent to the ME */
static volatile bool sPspMeResumeArmed; /* the ME was left halted (HALTED) before sleeping: on wake-up it can be hardware-reset and started again */
static volatile bool sPspMeResumed;      /* the ME is ready again after resuming: audio can use it again (picked up by psp_me_take_resumed) */
unsigned int gPspMeResumeOk, gPspMeResumeFail; /* diagnostic: ME resumes that went well / badly */
static volatile unsigned int sPspMeWakeCalls; /* diagnostic: times libme-core called meLibOnWake */
static unsigned int sPspMePwrFlags[6]; /* diagnostic: flags of the last 6 power notices (the most recent in [0]) */
static unsigned int sPspMePwrN0, sPspMePwrN1; /* diagnostic: calls to psp_me_power_event(0) / (1) */
static int sPspMeSuspState = -1;               /* diagnostic: ME state when it finished stopping before sleep (5 = HALTED) */
static int sPspMeResumeState = -1, sPspMeResumeProg = -1; /* diagnostic: ME state/progress when the resume gave up */
static bool sPspMeStuck;           /* a job exceeded PSP_ME_JOB_TIMEOUT_US and is being waited for without blocking */
static uint32_t sPspMeStuckT0;
unsigned int gPspMeTimeouts, gPspMeRecovered; /* log diagnostic: jobs that passed the timeout / finished late and recovered */
static int sPspMeBootTries; /* diagnostic: bit0 = first attempt, bit1 = retry from the savedata folder */
/* Trial before the audio goes back to the ME (after a wake-up or a restart). Measured on a PSP-3000: right after the reset on wake-up the ME
 * answers at once, but its first audio job took ~1.75 s every time (the CPU must not touch the audio state meanwhile, so the ring ran dry:
 * the 1-2 s of silence after waking). And a job past 3 s used to leave the audio on the CPU for the rest of the session. Now the CPU keeps
 * making the audio while the ME runs trial jobs that touch nothing shared; the audio is handed over only after a few fast ones in a row. */
static bool sPspMeProbing;
static uint32_t sPspMeProbeT0, sPspMeTrialT0;
static int sPspMeProbePass, sPspMeProbeN;
unsigned int gPspMeRestarts; /* diagnostic: ME restarts after a job stuck past PSP_ME_STUCK_DEAD_US */
static bool psp_me_restart(void);

__attribute__((noinline, aligned(4))) void meLibOnException(void) {
    sPspMeState = PSP_ME_STATE_FAULT;
    meLibSync();
    meLibHalt();
}

__attribute__((noinline, aligned(4))) void meLibOnExternalInterrupt(void) {
    sPspMeState = PSP_ME_STATE_FAULT;
    meLibSync();
    meLibHalt();
}

/* Sleep backstop. libme-core's system event handler calls these two hooks in kernel mode, inside the system's own suspend / resume sequence (which WAITS for them).
 * The normal way of stopping the ME is psp_me_power_event(1), from the power callback thread; but the system does not wait for that thread: if it has not finished
 * (it also closes the video and the WLAN) or it was frozen before it got to the ME, the console would go to sleep with the ME still running our loop, and the system
 * cannot turn it back on like that. meLibOnSleep checks it and, if needed, finishes the job itself (a few microseconds when the ME is idle).
 * It runs inside the system's sequence, so it makes NO system calls (no timers, no file access, no logging): the waits are counted in loop turns (each one reads the
 * ME's uncached state) and the facts are kept in the variables below, to be written to the power log after waking up.
 * The ME IS put into hardware reset here (see the end of meLibOnSleep) and stays there during the sleep; it is released later, with the console awake, in psp_me_power_event(0). */
#define PSP_ME_SYS_JOB_LOOPS 300000   /* ~100 ms: the job in progress */
#define PSP_ME_SYS_HALT_LOOPS 500000  /* ~150-250 ms: the halt after the stop order */
static volatile unsigned int sPspMeSysSleepCalls;  /* diagnostic: times the system suspend sequence called the hook */
static volatile int sPspMeSysSleepState = -1;      /* diagnostic: ME state when the system started to sleep */
static volatile int sPspMeSysSleepAct;             /* diagnostic: 0 = nothing to do, 1 = the hook stopped it, 2 = it could not (timeout) */
static volatile unsigned int sPspMeSysSleepLoops;  /* diagnostic: loop turns spent waiting in the hook */
static volatile int sPspMeWakeState = -1;          /* diagnostic: ME state when the system finished waking up */
static volatile bool sPspMeDcachePending;          /* the hook stopped the ME: the first thing that reads what it wrote must drop the old cache lines (see psp_me_cache_sync) */

__attribute__((noinline, aligned(4))) void meLibOnSleep(void) {
    uint32_t st = sPspMeState;
    unsigned int loops = 0;
    sPspMeSysSleepCalls++;
    sPspMeSysSleepState = (int) st;
    sPspMeSysSleepAct = 0;
    sPspMeSysSleepLoops = 0;
    if (sPspMeBootStarted && sPspMeBootResult >= 0 && (st == PSP_ME_STATE_IDLE || st == PSP_ME_STATE_GENERATE_AUDIO || st == PSP_ME_STATE_STOP)) {
        /* the ME is still running our loop: no more jobs, wait for the one in progress (the ME only looks at the stop order between jobs), order the stop and wait for it */
        sPspMeSuspended = true;
        while (sPspMeState == PSP_ME_STATE_GENERATE_AUDIO && loops < PSP_ME_SYS_JOB_LOOPS) {
            meLibSync();
            loops++;
        }
        if (sPspMeState == PSP_ME_STATE_IDLE) {
            sPspMeState = PSP_ME_STATE_STOP;
            meLibSync();
        }
        loops = 0;
        while (sPspMeState != PSP_ME_STATE_HALTED && sPspMeState != PSP_ME_STATE_FAULT && loops < PSP_ME_SYS_HALT_LOOPS) {
            meLibSync();
            loops++;
        }
        sPspMeSysSleepLoops = loops;
        if (sPspMeState == PSP_ME_STATE_HALTED) {
            /* the same preparation psp_me_power_event(1) does once the ME is halted (it is harmless if both run) */
            sPspMeProgress = 0;
            sPspMeState = PSP_ME_STATE_BOOTING;
            meLibSync();
            sPspMeResumeArmed = true;
            sPspMeInitialized = false;
            sPspMeSysSleepAct = 1;
        } else {
            sPspMeSysSleepAct = 2;
        }
        sPspMeDcachePending = true; /* (the cache is dropped later, outside this sequence) */
    }
    if (sPspMeBootStarted && sPspMeBootResult >= 0) {
        /* Hold the ME in hardware reset for the whole sleep, as libme-core's own default sleep hook does (HW_SYS_RESET_ENABLE = 0x14, the same value
         * meLibReset pulses). Halted is not enough: a halted ME is still out of reset and clocked, and after a LONG sleep (the console really powers
         * the chip down, the ME's memory is lost) it wakes up running from a reset vector whose code is gone, which hangs the whole resume (the console
         * lights up and shows nothing). Short sleeps keep the state, which is why only those woke up. One register write: no system calls, still safe here.
         * The reset is released later, with the console awake, by psp_me_power_event(0) (meLibReset copies the boot code again and pulses it). */
        HW_SYS_RESET_ENABLE = 0x14;
        meLibSync();
        sPspMeProgress = 0;
        sPspMeState = PSP_ME_STATE_BOOTING;
        sPspMeSuspended = true;
        sPspMeResumeArmed = true;
        sPspMeInitialized = false;
        sPspMeDcachePending = true;
        sPspMeSysSleepAct |= 4; /* the ME is held in reset now */
    }
}

/* The ME wrote the audio state while the main CPU may still hold old lines of it in its cache: after the hook stopped it, the first call that comes through here drops them. */
static void psp_me_cache_sync(void) {
    if (sPspMeDcachePending) {
        sPspMeDcachePending = false;
        sceKernelDcacheWritebackInvalidateAll();
    }
}

__attribute__((noinline, aligned(4))) void meLibOnWake(void) {
    sPspMeWakeCalls++;
    sPspMeWakeState = (int) sPspMeState;
}

/* Runs in kernel mode (via kcall): copies the ME boot code to its memory again and hardware-resets it (meLibReset),
 * the same thing meLibDefaultInit did the first time. */
static int psp_me_kreset(void) {
    meLibReset();
    return 0;
}

/* The ME's code, entered from meLibOnProcess (psp_me_entry.s) once its data cache has been initialized. Never returns. */
__attribute__((noinline, noreturn, aligned(4))) void psp_me_worker(void) {
    sPspMeProgress = PSP_ME_PROGRESS_ENTERED;
    meLibSync();

    do {
        meLibDelayPipeline();
    } while (sPspMeState == PSP_ME_STATE_BOOTING);

    sPspMeProgress = PSP_ME_PROGRESS_BOOT_RELEASED;
    meLibSync();
    sPspMeProgress = PSP_ME_PROGRESS_READY;
    meLibSync();

    while (sPspMeState != PSP_ME_STATE_STOP) {
        if (sPspMeState == PSP_ME_STATE_GENERATE_AUDIO) {
            int16_t *output = (int16_t *)(uintptr_t)sPspMeAudioOutput;
            uint32_t count = sPspMeJobCount;
            uint32_t i;

            /* The SM64 audio engine still builds and executes its ABI work as
             * one unit. Keep its mutable globals coherent until the mixer is
             * split into the command-list model used by the OOT port.
             * A "job" is 1..PSP_ME_JOB_MAX consecutive blocks: the main thread does not touch the audio state while the ME
             * works (see audio_psp_tick_begin / audio_psp_tick_end), so the caches of the two CPUs do not overwrite each other. */
            /* meLibDcacheWritebackInvalidateAll, not meCoreDcacheWritebackInvalidateAll: the meCore one is a jump into Sony's ME firmware image
             * (sysCall(64) at 0x88300000), whose address comes from a table picked ONCE at boot from the image found there, and that image differs
             * between models (libmecore's README). After a sleep the ME is reset and the firmware puts its image back: a stale table would jump into
             * the wrong code (suspected cause of the PSP Street's hard freezes after a wake, at the start of dialogs and cutscenes). The meLib one
             * is the same operation done directly (the standard Allegrex loop: two index writeback-invalidates per line, one per way), with no
             * firmware involved. */
            meLibDcacheWritebackInvalidateAll();
            if (count == 0) {
                /* trial job (psp_me_take_resumed): fixed work that touches no game or audio memory, only registers and the shared word,
                 * so the main CPU can keep synthesizing meanwhile. It measures whether the ME is really running at full speed. */
                uint32_t x = 1;
                for (i = 0; i < PSP_ME_PROBE_ITERS; i++) {
                    x = x * 1103515245u + 12345u;
                }
                sPspMeAudioOutput = x;
            }
            if (count > PSP_ME_JOB_MAX) {
                count = PSP_ME_JOB_MAX;
            }
            for (i = 0; i < count; i++) {
                const uint32_t frames = sPspMeJobFrames(i);
                audio_psp_generate_cpu(output, frames);
                output += frames * 2;
            }
            meLibDcacheWritebackInvalidateAll();
            meLibSync();
            sPspMeState = PSP_ME_STATE_IDLE;
            meLibSync();
        } else {
            meLibDelayPipeline();
        }
    }

    sPspMeState = PSP_ME_STATE_HALTED;
    meLibSync();
    meLibHalt();
    for (;;) {
    }
}

int psp_me_boot(void) {
    if (sPspMeBootStarted) {
        return sPspMeBootResult;
    }

    sPspMeState = PSP_ME_STATE_BOOTING;
    sPspMeProgress = 0;
    sPspMeAudioOutput = 0;
    sPspMeJobCount = 0;
    meLibSync();

    sPspMeBootStarted = true;
    /* libme-core writes "kcall.prx" in the CURRENT DIRECTORY of the PSP file system and loads it from there (-3 = it could not
     * write it). Depending on how the game is launched (.prx loader, read-only folder...) that directory may not be
     * writable; then the ME does not start and all the audio is synthesized on the main CPU (~20 % of CPU). First it is tried
     * as usual; if it fails with -3 it is repeated from the saved games folder, which is always writable. (sceIoChdir only
     * changes the kernel's directory; the game's libc relative paths do not change.) */
    sPspMeBootTries = 1;
    sPspMeBootResult = meLibDefaultInit();
    if (sPspMeBootResult == -3) {
        char path[FS_MAX_PATH];
        fs_resolve_path(path, sizeof(path), ".");
        if (sceIoChdir(path) >= 0) {
            sPspMeBootTries |= 2;
            sPspMeBootResult = meLibDefaultInit();
        }
    }
    return sPspMeBootResult;
}

bool psp_me_init(void) {
    uint32_t start;

    if (sPspMeInitialized) {
        return true;
    }
    if (psp_me_boot() < 0) {
        return false;
    }

    meLibSync();
    sPspMeState = PSP_ME_STATE_IDLE;
    meLibSync();

    start = sceKernelGetSystemTimeLow();
    while (sPspMeProgress != PSP_ME_PROGRESS_READY) {
        if ((sceKernelGetSystemTimeLow() - start) >= PSP_ME_READY_TIMEOUT_US) {
            sPspMeState = PSP_ME_STATE_STOP;
            meLibSync();
            return false;
        }
        sceKernelDelayThread(PSP_ME_POLL_US);
    }

    sPspMeInitialized = true;
    return true;
}

/* diagnostic for the log: 0 = meLibDefaultInit result (<0: failure), 1 = initialized, 2 = ME progress, 3 = state */
int psp_me_debug(int which) {
    switch (which) {
        case 0: return sPspMeBootStarted ? sPspMeBootResult : -999;
        case 1: return sPspMeInitialized ? 1 : 0;
        case 2: return (int) sPspMeProgress;
        case 4: return sPspMeBootTries;
        case 5: return sPspMeStuck ? 1 : 0;
        case 6: return (int) gPspMeResumeOk;
        case 7: return (int) gPspMeResumeFail;
        case 8: return (int) sPspMeWakeCalls;
        case 20: return (int) sPspMeSysSleepCalls;
        case 21: return sPspMeSysSleepState;
        case 22: return sPspMeSysSleepAct;
        case 23: return (int) sPspMeSysSleepLoops;
        case 24: return sPspMeWakeState;
        case 12: return (int) sPspMePwrN0;
        case 13: return (int) sPspMePwrN1;
        case 14: case 15: case 16: case 17: case 18: case 19: return (int) sPspMePwrFlags[which - 14];
        case 9: return sPspMeSuspState;
        case 10: return sPspMeResumeState;
        case 11: return sPspMeResumeProg;
        default: return (int) sPspMeState;
    }
}

bool psp_me_is_active(void) {
    return sPspMeInitialized;
}

/* Sends a job to the ME: "count" consecutive audio blocks (frames[i] samples each) written one after another in samples.
 * It does not wait: the main thread collects the result with psp_me_job_wait(). Returns false if the ME is not ready. */
bool psp_me_job_start(int16_t *samples, const uint32_t *frames, int count) {
    int i;

    psp_me_cache_sync();
    if (sPspMeSuspended || !sPspMeInitialized || (sPspMeState != PSP_ME_STATE_IDLE) || (samples == NULL) || (frames == NULL) || (count <= 0)
        || (count > PSP_ME_JOB_MAX)) {
        return false;
    }
    for (i = 0; i < count; i++) {
        sPspMeJobFrames(i) = frames[i];
    }
    sPspMeJobCount = (uint32_t) count;
    sPspMeAudioOutput = (uint32_t) (uintptr_t) samples;
    gPspMeBlocks += (unsigned int) count;

    /* Publish every Allegrex-owned audio input before releasing the ME. */
    sceKernelDcacheWritebackInvalidateAll();
    meLibSync();
    sPspMeState = PSP_ME_STATE_GENERATE_AUDIO;
    meLibSync();
    return true;
}

/* Waits for the ME to finish the job and brings the main thread's cache up to date (discards old lines of the audio state).
 * Normally the ME has already finished (it works while the CPU draws) and nothing is waited for.
 * Before, a SINGLE job that took longer than 1 s (seen when entering a level) froze the game for 1 s and disabled the ME for the whole
 * session (all the audio moved to the main CPU: ~5 ms per frame). Now: after PSP_ME_JOB_TIMEOUT_US BUSY is returned and the following
 * ticks only look (without blocking); if the ME finishes late that job is discarded and the ME keeps being used. While it is busy
 * the CPU does NOT synthesize (it would touch the same state as the ME); only if PSP_ME_STUCK_DEAD_US passes is it considered dead. */
int psp_me_job_wait(void) {
    uint32_t polls = 0;
    uint32_t t0;

    psp_me_cache_sync();
    if (!sPspMeInitialized) {
        return PSP_ME_WAIT_DEAD;
    }
    t0 = sceKernelGetSystemTimeLow();
    if (sPspMeStuck) {
        if (sPspMeState == PSP_ME_STATE_IDLE) {
            sPspMeStuck = false;
            gPspMeRecovered++;
            sceKernelDcacheWritebackInvalidateAll();
            return PSP_ME_WAIT_STALE;
        }
        if (sPspMeState != PSP_ME_STATE_GENERATE_AUDIO) {
            sPspMeInitialized = false;
            return PSP_ME_WAIT_DEAD;
        }
        if ((t0 - sPspMeStuckT0) >= PSP_ME_STUCK_DEAD_US) {
            /* Stuck for good. Before, the audio went to the CPU for the rest of the session while the ME might still be inside the job (both on the
             * same audio state). Now the ME is hardware-reset first (it stops touching memory at once), and started again: the audio goes to the CPU
             * and comes back to the ME only through the trial. */
            sPspMeStuck = false;
            sPspMeInitialized = false;
            if (!sPspMeSuspended) {
                gPspMeRestarts++;
                psp_plog("audio: ME job stuck for %u ms, restarting the ME", (unsigned) ((t0 - sPspMeStuckT0) / 1000U));
                (void) psp_me_restart();
            }
            return PSP_ME_WAIT_DEAD;
        }
        return PSP_ME_WAIT_BUSY;
    }
    while (sPspMeState == PSP_ME_STATE_GENERATE_AUDIO) {
        if ((sceKernelGetSystemTimeLow() - t0) >= PSP_ME_JOB_TIMEOUT_US) {
            break;
        }
        meLibSync();
        polls++;
        sceKernelDelayThread(PSP_ME_POLL_US);
    }
    if (polls) {
        gPspMePolls += polls;
        gPspMeUs += sceKernelGetSystemTimeLow() - t0;
        gPspMeWaits++;
    }
    if (sPspMeState == PSP_ME_STATE_GENERATE_AUDIO) {
        sPspMeStuck = true;
        sPspMeStuckT0 = t0;
        gPspMeTimeouts++;
        return PSP_ME_WAIT_BUSY;
    }
    if (sPspMeState != PSP_ME_STATE_IDLE) {
        sPspMeInitialized = false; /* FAULT / HALTED: the ME stopped, there is no way back */
        return PSP_ME_WAIT_DEAD;
    }

    /* Discard stale Allegrex cache lines after the ME published audio state
     * and PCM. */
    sceKernelDcacheWritebackInvalidateAll();
    return PSP_ME_WAIT_DONE;
}


/* Console suspend. The ME runs OUR code in an endless loop (polling the shared state); if the console goes to sleep with the ME like that,
 * the system cannot turn it back on at resume (the ME has to be stopped). That is why, on suspend: no more jobs are sent, it
 * waits for the one in progress to finish (the ME only looks at the stop order between jobs: if it were requested with a job running, when it finished
 * it would overwrite it with IDLE and the order would be lost), it is ordered to stop and it waits for it to be halted. Meanwhile the audio goes to the CPU.
 * On resume (RESUME_COMPLETE) the meLibOnWake hook has already hardware-reset it: here it is given the start order again, it waits for it to be
 * ready and the audio is notified (psp_me_take_resumed). If anything fails or takes too long, the audio simply stays on the CPU. */
void psp_me_note_flags(int flags) {
    int i;
    for (i = 5; i > 0; i--) {
        sPspMePwrFlags[i] = sPspMePwrFlags[i - 1];
    }
    sPspMePwrFlags[0] = (unsigned int) flags;
}

static void psp_me_power_event_suspend(void);

void psp_me_power_event(int suspending) {

    if (suspending) {
        sPspMePwrN1++;
    } else {
        sPspMePwrN0++;
    }

    if (!suspending) {
        psp_plog("  ME resume: armed %d, sleep hook calls %u act %d state-at-sleep %d loops %u", (int) sPspMeResumeArmed, sPspMeSysSleepCalls, sPspMeSysSleepAct,
                 sPspMeSysSleepState, sPspMeSysSleepLoops);
        if (!sPspMeResumeArmed) {
            return;
        }
        sPspMeResumeArmed = false;
        if (psp_me_restart()) {
            sPspMeSuspended = false;
            gPspMeResumeOk++;
        } else {
            sPspMeSuspended = false;
            gPspMeResumeFail++;
        }
        return;
    }
    if (sPspMeSuspended) {
        return; /* already suspended (repeated notice): the permission to resume is not lost */
    }
    psp_me_power_event_suspend();
}

/* hardware reset + boot of the ME (on wake-up, or to get rid of a stuck job). True: running our loop and IDLE; then the audio is offered back
 * through the trial (psp_me_take_resumed). False: left with the stop order, the audio stays on the CPU. */
static bool psp_me_restart(void) {
    uint32_t t0;
    {
        /* the boot reset is done (in kernel mode) and it is released with IDLE (meLibOnProcess waits for BOOTING); if it is not ready within 600 ms
         * the reset is repeated once */
        int attempt;
        for (attempt = 0; attempt < 2; attempt++) {
            sPspMeProgress = 0;
            sPspMeState = PSP_ME_STATE_BOOTING;
            meLibSync();
            kcall(psp_me_kreset, 0);
            sPspMeState = PSP_ME_STATE_IDLE;
            meLibSync();
            t0 = sceKernelGetSystemTimeLow();
            while ((sPspMeProgress != PSP_ME_PROGRESS_READY) && ((sceKernelGetSystemTimeLow() - t0) < 600000)) {
                sceKernelDelayThread(500);
            }
            psp_plog("  ME reset attempt %d: %s after %u ms (state %d progress %d)", attempt + 1, (sPspMeProgress == PSP_ME_PROGRESS_READY) ? "ready" : "NOT ready",
                     (unsigned) ((sceKernelGetSystemTimeLow() - t0) / 1000U), (int) sPspMeState, (int) sPspMeProgress);
            if (sPspMeProgress == PSP_ME_PROGRESS_READY) {
                break;
            }
        }
        if (sPspMeProgress == PSP_ME_PROGRESS_READY) {
            sPspMeStuck = false;
            sceKernelDcacheWritebackInvalidateAll();
            sPspMeInitialized = true;
            sPspMeProbing = false;
            sPspMeProbePass = 0;
            sPspMeProbeN = 0;
            sPspMeTrialT0 = sceKernelGetSystemTimeLow();
            sPspMeResumed = true;
            return true;
        }
        sPspMeResumeState = (int) sPspMeState;
        sPspMeResumeProg = (int) sPspMeProgress;
        sPspMeState = PSP_ME_STATE_STOP; /* in case it ever starts later, it should stop */
        meLibSync();
        sPspMeInitialized = false;
        return false;
    }
}

static void psp_me_power_event_suspend(void) {
    uint32_t t0;
    uint32_t st;

    sPspMeSuspended = true;
    sPspMeResumeArmed = false;
    if (!sPspMeBootStarted || (sPspMeBootResult < 0) || !sPspMeInitialized) {
        return;
    }
    sceKernelDelayThread(3000); /* a psp_me_job_start that already passed the check finishes publishing its job */
    t0 = sceKernelGetSystemTimeLow();
    for (;;) {
        st = sPspMeState;
        if (st == PSP_ME_STATE_IDLE) {
            sPspMeState = PSP_ME_STATE_STOP;
            meLibSync();
            break;
        }
        if (st != PSP_ME_STATE_GENERATE_AUDIO) {
            break; /* already halted / failure / stopping */
        }
        if ((sceKernelGetSystemTimeLow() - t0) >= 400000) {
            break;
        }
        meLibSync();
        sceKernelDelayThread(500);
    }
    t0 = sceKernelGetSystemTimeLow();
    while ((sPspMeState != PSP_ME_STATE_HALTED) && ((sceKernelGetSystemTimeLow() - t0) < PSP_ME_READY_TIMEOUT_US)) {
        sceKernelDelayThread(PSP_ME_POLL_US);
    }
    sPspMeSuspState = (int) sPspMeState;
    psp_plog("  ME suspend: state %d (%s) after %u ms", sPspMeSuspState, (sPspMeState == PSP_ME_STATE_HALTED) ? "halted" : "NOT halted",
             (unsigned) ((sceKernelGetSystemTimeLow() - t0) / 1000U));
    if (sPspMeState == PSP_ME_STATE_HALTED) {
        /* really halted: the state is prepared for the next start and the reset on wake-up is allowed */
        sPspMeProgress = 0;
        sPspMeState = PSP_ME_STATE_BOOTING;
        meLibSync();
        sPspMeResumeArmed = true;
    }
    sceKernelDcacheWritebackInvalidateAll(); /* the last thing the ME wrote (audio state) must be read from memory */
    sPspMeInitialized = false;
}

/* true only once when the ME is ready again after resuming (called by the audio producer thread between two syntheses on the CPU) */
bool psp_me_take_resumed(void) {
    uint32_t now, dt;

    if (!sPspMeResumed || sPspMeSuspended || !sPspMeInitialized) {
        return false;
    }
    now = sceKernelGetSystemTimeLow();
    if (!sPspMeProbing) {
        if (sPspMeState != PSP_ME_STATE_IDLE) {
            return false;
        }
        /* a trial job (count 0): see meLibOnProcess */
        sPspMeJobCount = 0;
        meLibSync();
        sPspMeState = PSP_ME_STATE_GENERATE_AUDIO;
        meLibSync();
        sPspMeProbeT0 = now;
        sPspMeProbing = true;
        return false;
    }
    if (sPspMeState == PSP_ME_STATE_GENERATE_AUDIO) {
        return false; /* still on it (the CPU keeps making the audio) */
    }
    sPspMeProbing = false;
    dt = now - sPspMeProbeT0;
    sPspMeProbeN++;
    if (sPspMeState != PSP_ME_STATE_IDLE) {
        psp_plog("  ME trial: the ME stopped (state %d), audio stays on the CPU", (int) sPspMeState);
        sPspMeResumed = false;
        sPspMeInitialized = false;
        return false;
    }
    if (sPspMeProbeN <= 40) {
        psp_plog("  ME trial %d: %u.%u ms", sPspMeProbeN, (unsigned) (dt / 1000U), (unsigned) ((dt / 100U) % 10U));
    }
    if (dt > PSP_ME_PROBE_OK_US) {
        sPspMeProbePass = 0;
        return false;
    }
    if (++sPspMeProbePass < PSP_ME_PROBE_PASSES) {
        return false;
    }
    psp_plog("  ME passed the trial: %d jobs, %u ms after the restart", sPspMeProbeN, (unsigned) ((now - sPspMeTrialT0) / 1000U));
    sPspMeResumed = false;
    return true;
}

void psp_me_shutdown(void) {
    uint32_t start;

    if (!sPspMeBootStarted || (sPspMeBootResult < 0)) {
        return;
    }
    /* No more jobs from now on (the main thread keeps running while the exit callback shuts everything down). */
    sPspMeSuspended = true;
    if (sPspMeState == PSP_ME_STATE_HALTED || sPspMeResumeArmed) {
        /* Already halted (by a suspend or by a fault): nothing is running on the ME. */
        sPspMeInitialized = false;
        return;
    }
    sceKernelDelayThread(3000); /* a psp_me_job_start that already passed its check finishes publishing the job */

    /* The ME only looks at the stop order between two jobs: a job that finishes after STOP was written overwrites it with IDLE and the order is lost
     * (the ME would then keep running our loop after the game exits, which the system does not survive). So the job in progress is waited for first and
     * STOP is written again if the state goes back to IDLE while waiting for the halt. */
    start = sceKernelGetSystemTimeLow();
    while ((sPspMeState == PSP_ME_STATE_GENERATE_AUDIO) && ((sceKernelGetSystemTimeLow() - start) < 400000)) {
        meLibSync();
        sceKernelDelayThread(PSP_ME_POLL_US);
    }
    start = sceKernelGetSystemTimeLow();
    while ((sPspMeState != PSP_ME_STATE_HALTED) && (sPspMeState != PSP_ME_STATE_FAULT) &&
           ((sceKernelGetSystemTimeLow() - start) < 500000)) {
        if (sPspMeState != PSP_ME_STATE_STOP && sPspMeState != PSP_ME_STATE_GENERATE_AUDIO) {
            sPspMeState = PSP_ME_STATE_STOP;
        }
        meLibSync();
        sceKernelDelayThread(PSP_ME_POLL_US);
    }
    sPspMeInitialized = false;
}

#endif
