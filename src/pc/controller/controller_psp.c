#if defined(TARGET_PSP)

#include <stdbool.h>
#include <pspctrl.h>
#include <ultra64.h>

#include <math.h>
#include "controller_api.h"
#include "../configfile.h"

extern int gPspOptStickResp; /* game/psp_options.c: Stick Response, 0 = Original, 1 = Precise */

/* PSP physical state from the last sampling (read by the options menu to navigate and to assign buttons without depending on the mapping).
 * Stick: -128..127, up and right positive. */
unsigned int gPspRawButtons;
int gPspRawStickX;
int gPspRawStickY;

static void controller_psp_init(void) {
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
    // consider using sceCtrlSetIdleCancelThreshold
}

// n64 controls https://strategywiki.org/wiki/Super_Mario_64/Controls
// PSP -> N64 control mapping
//  SQUARE   -> B
//  CROSS    -> A
//  TRIANGLE -> L Trigger /* Literally unused in the game */
//  CIRCLE   -> Z Trigger
//  L Trig   -> Z Trigger
//  R Trig   -> R Trigger
//  Analog   -> Move
//  Start    -> Start
//  DPad     -> Camera buttons

static void controller_psp_read(OSContPad *pad) {
    static SceCtrlData data;

    if (!sceCtrlPeekBufferPositive(&data, 1))
        return;

    gPspRawButtons = data.Buttons;
    gPspRawStickX = (int) data.Lx - 128;
    gPspRawStickY = 127 - (int) data.Ly;

    const char stickH = data.Lx+0x80;
    const char stickV = 0xff-(data.Ly+0x80);
    uint32_t magnitude_sq = (uint32_t)(stickH * stickH) + (uint32_t)(stickV * stickV);

    if (magnitude_sq > (uint32_t)(configDeadzone * configDeadzone)) {
        if (gPspOptStickResp) {
            /* Stick Response "Precise": the game runs at full speed from a push of about 70 (of 127), so on the PSP's short stick most of its
             * travel is already a full run. Here the push past the dead zone is spread over the stick's whole travel instead (up to 120, where
             * every PSP stick still gets), in the same direction: walking and tiptoeing get more room, a full push still runs. Starting at 12
             * keeps a small diagonal push above the game's own 8 per axis, so the first step past the dead zone always moves Mario. */
            const float mag = sqrtf((float) magnitude_sq);
            const float dz = (float) configDeadzone;
            const float span = (120.0f - dz > 16.0f) ? 120.0f - dz : 16.0f;
            float out = 12.0f + (mag - dz) * (60.0f / span);
            if (out > 80.0f) {
                out = 80.0f;
            }
            pad->stick_x = (s8) ((float) stickH * (out / mag));
            pad->stick_y = (s8) ((float) stickV * (out / mag));
        } else {
            pad->stick_x = stickH;
            pad->stick_y = stickV;
        }
    }

    if (data.Buttons & configKeyStart)
        pad->button |= START_BUTTON;
    if (data.Buttons & configKeyB)
        pad->button |= B_BUTTON;
    if (data.Buttons & configKeyA)
        pad->button |= A_BUTTON;
    if (data.Buttons & configKeyL)
        pad->button |= L_TRIG;
    if (data.Buttons & configKeyZ)
        pad->button |= Z_TRIG;
    if (data.Buttons & configKeyR)
        pad->button |= R_TRIG;
    if (data.Buttons & configKeyCUp)
        pad->button |= U_CBUTTONS;
    if (data.Buttons & configKeyCDown)
        pad->button |= D_CBUTTONS;
    if (data.Buttons & configKeyCLeft)
        pad->button |= L_CBUTTONS;
    if (data.Buttons & configKeyCRight)
        pad->button |= R_CBUTTONS;

}

struct ControllerAPI controller_psp = {
    controller_psp_init,
    controller_psp_read
};

#endif
