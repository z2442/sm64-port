/* Media Engine entry: me-core's start-up code calls meLibOnProcess() right after resetting the ME.
 *
 * After a long sleep the ME has been powered off, and a cache that has just been powered on holds garbage: lines may look valid AND dirty
 * for random addresses. The first writeback (meLibDcacheWritebackInvalidateAll at every audio job, or any line eviction) would write that
 * garbage into main RAM, at random places of the game's memory (suspected cause of the castle collision broken after resuming on a PSP
 * Street). MIPS caches must be initialized with Index Store Tag before use, and me-core's start-up does not do it, so it is done here,
 * before any C code uses the stack: every data cache tag is cleared WITHOUT writing anything back.
 *
 * This is the same Allegrex index tag invalidation as iplsdk's cache reset; the approach follows z2442's oot-PSP
 * (src/port/psp/oot_psp_me_entry.s). Nothing the ME holds is lost: the game's data was written back by the last job before the reset. */
    .set noreorder
    .set noat
    .section .text.meLibOnProcess, "ax", @progbits
    .align 2
    .globl meLibOnProcess
    .type meLibOnProcess, @function
    .ent meLibOnProcess
meLibOnProcess:
    /* data cache size from Config (bits 6..8): 4 KiB << n; one 64-byte line index per step, both ways (0x11 / 0x13) */
    mfc0    $t0, $16
    ext     $t0, $t0, 6, 3
    li      $t2, 0x1000
    sllv    $t2, $t2, $t0
    mtc0    $zero, $28          /* TagLo = 0: invalid line */
    mtc0    $zero, $29          /* TagHi = 0 */
    sync
    move    $t1, $zero
1:
    cache   0x11, 0($t1)
    cache   0x13, 0($t1)
    addiu   $t1, $t1, 64
    bne     $t1, $t2, 1b
    nop
    sync

    /* continue in C (cached segment); psp_me_worker never returns */
    lui     $t9, %hi(psp_me_worker)
    addiu   $t9, $t9, %lo(psp_me_worker)
    li      $t0, 0x80000000
    or      $t9, $t9, $t0
    jr      $t9
    nop
    .end meLibOnProcess
    .size meLibOnProcess, . - meLibOnProcess
