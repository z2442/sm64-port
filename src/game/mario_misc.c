#include <PR/ultratypes.h>

#include "sm64.h"
#include "area.h"
#include "audio/external.h"
#include "behavior_actions.h"
#include "behavior_data.h"
#include "camera.h"
#include "dialog_ids.h"
#include "engine/behavior_script.h"
#include "engine/graph_node.h"
#include "engine/math_util.h"
#include "envfx_snow.h"
#include "game_init.h"
#include "goddard/renderer.h"
#include "interaction.h"
#include "level_update.h"
#include "mario_misc.h"
#include "memory.h"
#include "object_helpers.h"
#include "object_list_processor.h"
#include "rendering_graph_node.h"
#include "save_file.h"
#include "skybox.h"
#include "sound_init.h"
#include "pc/psp_netplay.h"

#define TOAD_STAR_1_REQUIREMENT 12
#define TOAD_STAR_2_REQUIREMENT 25
#define TOAD_STAR_3_REQUIREMENT 35

#define TOAD_STAR_1_DIALOG DIALOG_082
#define TOAD_STAR_2_DIALOG DIALOG_076
#define TOAD_STAR_3_DIALOG DIALOG_083

#define TOAD_STAR_1_DIALOG_AFTER DIALOG_154
#define TOAD_STAR_2_DIALOG_AFTER DIALOG_155
#define TOAD_STAR_3_DIALOG_AFTER DIALOG_156

enum ToadMessageStates {
    TOAD_MESSAGE_FADED,
    TOAD_MESSAGE_OPAQUE,
    TOAD_MESSAGE_OPACIFYING,
    TOAD_MESSAGE_FADING,
    TOAD_MESSAGE_TALKING
};

enum UnlockDoorStarStates {
    UNLOCK_DOOR_STAR_RISING,
    UNLOCK_DOOR_STAR_WAITING,
    UNLOCK_DOOR_STAR_SPAWNING_PARTICLES,
    UNLOCK_DOOR_STAR_DONE
};

/**
 * The eye texture on succesive frames of Mario's blink animation.
 * He intentionally blinks twice each time.
 */
static s8 gMarioBlinkAnimation[7] = { 1, 2, 1, 0, 1, 2, 1 };

/**
 * The scale values per frame for Mario's foot/hand for his attack animation
 * There are 3 scale animations in groups of 6 frames.
 * The first animation starts at frame index 3 and goes down, the others start at frame index 5.
 * The values get divided by 10 before assigning, so e.g. 12 gives a scale factor 1.2.
 * All combined, this means e.g. the first animation scales Mario's fist by {2.4, 1.6, 1.2, 1.0} on
 * successive frames.
 */
static s8 gMarioAttackScaleAnimation[3 * 6] = {
    10, 12, 16, 24, 10, 10, 10, 14, 20, 30, 10, 10, 10, 16, 20, 26, 26, 20,
};

struct MarioBodyState gBodyStates[2]; // 2nd is never accessed in practice, most likely Luigi related

/* WLAN multiplayer: the other player's model has a body state of its own (torso tilt, head, hands, eyes, cap and power-up look), so it never
 * borrows the local Mario's. Without PSP_NETPLAY these are the original accesses. */
#if defined(TARGET_PSP) && PSP_NETPLAY
#define BODY_STATE(i) psp_np_game_body_state(i)
#define NP_DRAWING_REMOTE() psp_np_game_drawing_remote()
#else
#define BODY_STATE(i) (&gBodyStates[(i)])
#define NP_DRAWING_REMOTE() 0
#endif
struct GraphNodeObject gMirrorMario;  // copy of Mario's geo node for drawing mirror Mario
struct GraphNodeObject gMirrorRemote; /* PSP WLAN multiplayer: the same for the other player (sm64coopdx mirrors every player) */

// This whole file is weirdly organized. It has to be the same file due
// to rodata boundaries and function aligns, which means the programmer
// treated this like a "misc" file for vaguely Mario related things
// (message NPC related things, the Mario head geo, and Mario geo
// functions)

#ifdef TARGET_PSP
/* 60 fps for Mario's head (title and game over screens). Goddard makes its own matrices and vertices once per tick into two
 * buffers that take turns, so the previous tick's list is still intact. For the in-between frame, a copy of this tick's
 * list is made where each matrix (and group of vertices) is halfway between the previous tick's matching one and this
 * one's (gd_pair_matrices says which one is which, the sparks included). If a joint turned too much to be averaged, or
 * there is no room in the draw list, the whole head is drawn as in this tick, as before. Only the lists that change
 * are copied. */
#include <string.h>
extern Gfx *gGeoGeneratedListInterp;
static Gfx *sGdPrevList[4];
static u32 sGdPrevTimer[4];

#define GD_MAX_FLAT 1024
static const Mtx *sGdPrevMtx[GD_MAX_FLAT];
static u32 sGdPrevMtxSig[GD_MAX_FLAT];
static const Mtx *sGdCurMtx[GD_MAX_FLAT];
static u32 sGdCurMtxSig[GD_MAX_FLAT];
static s16 sGdPair[GD_MAX_FLAT];   /* this tick's n-th matrix -> the previous tick's one it is (-1: none) */
static int sGdAbort;
static u8 sGdParticle[GD_MAX_FLAT]; /* (this tick's n-th matrix is a particle: if it cannot be averaged it is just left) */
static const Gfx *sGdPrevVtx[GD_MAX_FLAT];
static int sGdPrevMtxN, sGdPrevVtxN, sGdMtxK, sGdVtxK;

static void gd_flatten(const Gfx *g, int depth, int *nm, int *nv, int store);

/* The next vertex, matrix or call command of a list (NULL at its end). */
static const Gfx *gd_next_data_cmd(const Gfx *g) {
    int guard = 0;
    for (; guard < 4096; g++, guard++) {
        u8 op = (u8) (g->words.w0 >> 24);
        if (op == G_VTX || op == G_MTX || op == G_DL) {
            return g;
        }
        if (op == (u8) G_ENDDL) {
            return NULL;
        }
    }
    return NULL;
}

/* What a matrix is used for: the next vertex or call command after it in its list (its kind, and how many vertices it
 * loads or the list it calls loads). Two joints of the same kind have the same one; a matrix paired with another joint's
 * would not. */
static u32 gd_mtx_sig(const Gfx *g, int depth) {
    g = gd_next_data_cmd(g + 1);
    if (g == NULL) {
        return 0;
    } else {
        u8 op = (u8) (g->words.w0 >> 24);
        if (op == G_VTX) {
            return (1u << 24) | ((g->words.w0 >> 12) & 0xFF);
        } else if (op == G_DL) {
            int m = 0, v = 0;
            gd_flatten((const Gfx *) g->words.w1, depth + 1, &m, &v, 0);
            return (2u << 24) | ((u32) (m & 0xFF) << 16) | (u32) (v & 0xFFFF);
        }
        return 3u << 24; /* (another matrix) */
    }
}

/* Every matrix and vertex command of a list and the lists it calls, in the order they are run. */
static void gd_flatten(const Gfx *g, int depth, int *nm, int *nv, int store) {
    int guard = 0;
    if (depth > 8) {
        return;
    }
    for (; guard < 4096; g++, guard++) {
        u8 op = (u8) (g->words.w0 >> 24);
        if (op == G_MTX) {
            if (store == 1 && *nm < GD_MAX_FLAT) {
                sGdPrevMtx[*nm] = (const Mtx *) g->words.w1;
                sGdPrevMtxSig[*nm] = gd_mtx_sig(g, depth);
            } else if (store == 2 && *nm < GD_MAX_FLAT) {
                sGdCurMtx[*nm] = (const Mtx *) g->words.w1;
                sGdCurMtxSig[*nm] = gd_mtx_sig(g, depth);
            }
            (*nm)++;
        } else if (op == G_VTX) {
            if (store == 1 && *nv < GD_MAX_FLAT) {
                sGdPrevVtx[*nv] = g;
            }
            (*nv)++;
        } else if (op == G_DL) {
            gd_flatten((const Gfx *) g->words.w1, depth + 1, nm, nv, store);
            if ((g->words.w0 >> 16) & 1) {
                return; /* (a branch: this list ends there) */
            }
        } else if (op == (u8) G_ENDDL) {
            return;
        }
    }
}

/* The in-between copy of a list, or the list itself when nothing in it (or in what it calls) changes. */
static const Gfx *gd_interp_copy(const Gfx *list, int depth) {
    u8 *mark = gGfxPoolEnd;
    const Gfx *g;
    Gfx *out;
    int n = 0, changed = 0, i;
    if (depth > 8) {
        return list;
    }
    for (g = list; ; g++) { /* length (up to the end or a branch) */
        u8 op = (u8) (g->words.w0 >> 24);
        n++;
        if (op == (u8) G_ENDDL || (op == G_DL && ((g->words.w0 >> 16) & 1)) || n > 4096) {
            break;
        }
    }
    if (n > 4096 || (out = alloc_display_list(n * sizeof(Gfx))) == NULL) {
        return list;
    }
    memcpy(out, list, n * sizeof(Gfx));
    for (i = 0; i < n; i++) {
        u8 op = (u8) (out[i].words.w0 >> 24);
        if (op == G_MTX) {
            const int kc = sGdMtxK++;
            const int k = (kc >= 0 && kc < GD_MAX_FLAT) ? sGdPair[kc] : -1;
            const float *mc = &((const Mtx *) out[i].words.w1)->m[0][0];
            const float *mp;
            float diff = 0.0f, size = 0.0f;
            Mtx *mo;
            int e;
            if (k < 0 || (const float *) (mp = &sGdPrevMtx[k]->m[0][0]) == mc) {
                continue; /* (no pair: as it is) */
            }
            for (e = 0; e < 16; e++) {
                if ((e & 3) != 3 && e < 12) { /* the rotation and scale part (the 3x3 corner) */
                    diff += fabsf(mp[e] - mc[e]);
                    size += fabsf(mc[e]);
                }
            }
            /* A joint that turned a lot in one tick (an eyelid snapping open...) cannot be averaged: halfway between two
             * very different rotations is a squashed one. Then the whole head is drawn as in this tick (averaging the other
             * joints but not this one would pull the head out of shape for that frame). */
            if (diff > size * 0.25f) {
                if (!sGdParticle[kc]) {
                    sGdAbort = 1;
                }
                continue;
            }
            if ((mo = alloc_display_list(sizeof(Mtx))) == NULL) {
                sGdAbort = 1;
                continue;
            }
            for (e = 0; e < 16; e++) {
                (&mo->m[0][0])[e] = (mp[e] + mc[e]) * 0.5f;
            }
            out[i].words.w1 = (uintptr_t) mo;
            changed = 1;
        } else if (op == G_VTX) {
            const int k = sGdVtxK++;
            const Gfx *pg;
            const Vtx *vc = (const Vtx *) out[i].words.w1;
            const Vtx *vp;
            Vtx *vo;
            int cnt = (int) ((out[i].words.w0 >> 12) & 0xFF), e;
            if (k < 0 || k >= GD_MAX_FLAT || k >= sGdPrevVtxN) {
                continue;
            }
            pg = sGdPrevVtx[k];
            vp = (const Vtx *) pg->words.w1;
            if (vp == vc || cnt <= 4 || cnt != (int) ((pg->words.w0 >> 12) & 0xFF)) { /* (a few vertices: a spark, left as it is) */
                continue;
            }
            for (e = 0; e < cnt; e++) {
                if (vp[e].v.ob[0] != vc[e].v.ob[0] || vp[e].v.ob[1] != vc[e].v.ob[1] || vp[e].v.ob[2] != vc[e].v.ob[2]) {
                    break;
                }
            }
            if (e == cnt || (vo = alloc_display_list(cnt * sizeof(Vtx))) == NULL) {
                continue; /* the same vertices (they are moved by the matrices) */
            }
            for (e = 0; e < cnt; e++) {
                vo[e] = vc[e];
                vo[e].v.ob[0] = (vp[e].v.ob[0] + vc[e].v.ob[0]) * 0.5f;
                vo[e].v.ob[1] = (vp[e].v.ob[1] + vc[e].v.ob[1]) * 0.5f;
                vo[e].v.ob[2] = (vp[e].v.ob[2] + vc[e].v.ob[2]) * 0.5f;
            }
            out[i].words.w1 = (uintptr_t) vo;
            changed = 1;
        } else if (op == G_DL) {
            const Gfx *sub = gd_interp_copy((const Gfx *) out[i].words.w1, depth + 1);
            if (sub != (const Gfx *) out[i].words.w1) {
                out[i].words.w1 = (uintptr_t) sub;
                changed = 1;
            }
        }
    }
    if (!changed) {
        gGfxPoolEnd = mark; /* (nothing changed: give the copy back; this pool is a stack) */
        return list;
    }
    return out;
}

#define GD_SPARK_SIG ((2u << 24) | 1u) /* a matrix followed by a one-vertex list: a spark */

/* Pairs this tick's matrices with the previous tick's. Each kind of joint (what its matrix is used for, gd_mtx_sig) is
 * paired on its own. If both ticks have the same number of that kind and it is not a spark: in order, Goddard draws its
 * joints in the same order every tick. Otherwise (sparks and stars come and go): Goddard keeps its particles in a list,
 * so the ones that are still alive keep their order, and new ones are added and dead ones taken out; the two sequences
 * are aligned (with gaps for the new and dead ones) so that each particle is paired with one close enough to be itself
 * one tick later. */
#define GD_SEQ_MAX 96
static float sGdAlign[GD_SEQ_MAX + 1][GD_SEQ_MAX + 1];

static float gd_particle_dist(int ci, int pj) {
    const float *mc = &sGdCurMtx[ci]->m[0][0];
    const float *mp = &sGdPrevMtx[pj]->m[0][0];
    return fabsf(mp[12] - mc[12]) + fabsf(mp[13] - mc[13]) + fabsf(mp[14] - mc[14]);
}

static void gd_align_particles(const s16 *cs, int nc, const s16 *ps, int np) {
    const float gap = 90.0f;   /* a particle born or gone */
    const float maxD = 150.0f; /* farther than this from where it was: not the same particle */
    int i, j;
    for (i = nc; i >= 0; i--) {
        for (j = np; j >= 0; j--) {
            float best;
            if (i == nc) {
                sGdAlign[i][j] = gap * (np - j);
                continue;
            }
            if (j == np) {
                sGdAlign[i][j] = gap * (nc - i);
                continue;
            }
            best = MIN(sGdAlign[i + 1][j], sGdAlign[i][j + 1]) + gap;
            {
                const float d = gd_particle_dist(cs[i], ps[j]);
                if (d <= maxD && sGdAlign[i + 1][j + 1] + d < best) {
                    best = sGdAlign[i + 1][j + 1] + d;
                }
            }
            sGdAlign[i][j] = best;
        }
    }
    for (i = 0, j = 0; i < nc && j < np; ) {
        const float d = gd_particle_dist(cs[i], ps[j]);
        if (d <= maxD && sGdAlign[i][j] == sGdAlign[i + 1][j + 1] + d) {
            sGdPair[cs[i]] = ps[j];
            i++;
            j++;
        } else if (sGdAlign[i][j] == sGdAlign[i + 1][j] + gap) {
            i++;
        } else {
            j++;
        }
    }
}

static void gd_pair_matrices(int nc, int np) {
    static s16 cs[GD_SEQ_MAX], ps[GD_SEQ_MAX];
    static u8 done[GD_MAX_FLAT];
    int i, j;
    memset(done, 0, nc);
    for (i = 0; i < nc; i++) {
        sGdPair[i] = -1;
        sGdParticle[i] = 0;
    }
    for (i = 0; i < nc; i++) {
        const u32 sig = sGdCurMtxSig[i];
        int ncs = 0, nps = 0, k;
        if (done[i]) {
            continue;
        }
        for (j = i; j < nc; j++) {
            if (sGdCurMtxSig[j] == sig) {
                done[j] = 1;
                if (ncs < GD_SEQ_MAX) {
                    cs[ncs] = (s16) j;
                }
                ncs++;
            }
        }
        for (j = 0; j < np; j++) {
            if (sGdPrevMtxSig[j] == sig) {
                if (nps < GD_SEQ_MAX) {
                    ps[nps] = (s16) j;
                }
                nps++;
            }
        }
        if (ncs == nps && sig != GD_SPARK_SIG && ncs <= GD_SEQ_MAX) {
            for (k = 0; k < ncs; k++) {
                sGdPair[cs[k]] = ps[k]; /* a joint of the head: same place in the order */
            }
        } else if (ncs <= GD_SEQ_MAX && nps <= GD_SEQ_MAX) {
            for (k = 0; k < ncs; k++) {
                sGdParticle[cs[k]] = 1;
            }
            gd_align_particles(cs, ncs, ps, nps);
        }
    }
}

static Gfx *gd_interp_list(const Gfx *cur, const Gfx *prev) {
    int curMtxN = 0, curVtxN = 0;
    u8 *mark = gGfxPoolEnd;
    const Gfx *res;
    sGdPrevMtxN = sGdPrevVtxN = 0;
    gd_flatten(prev, 0, &sGdPrevMtxN, &sGdPrevVtxN, 1);
    gd_flatten(cur, 0, &curMtxN, &curVtxN, 2);
    if (sGdPrevMtxN > GD_MAX_FLAT || curMtxN > GD_MAX_FLAT) {
        return NULL;
    }
    gd_pair_matrices(curMtxN, sGdPrevMtxN);
    sGdMtxK = 0;
    /* vertex groups: counted from the end (the sparks' ones come first and are left alone anyway) */
    sGdVtxK = (sGdPrevVtxN > GD_MAX_FLAT || curVtxN > GD_MAX_FLAT) ? -100000 : sGdPrevVtxN - curVtxN;
    sGdAbort = 0;
    res = gd_interp_copy(cur, 0);
    if (sGdAbort) {
        gGfxPoolEnd = mark; /* (give the copy back) */
        return NULL;
    }
    return (res != cur) ? (Gfx *) res : NULL;
}
#endif

/**
 * Geo node script that draws Mario's head on the title screen.
 */
Gfx *geo_draw_mario_head_goddard(s32 callContext, struct GraphNode *node, Mat4 *c) {
    Gfx *gfx = NULL;
    s16 sfx = 0;
    struct GraphNodeGenerated *asGenerated = (struct GraphNodeGenerated *) node;
    UNUSED Mat4 *transform = c;

    if (callContext == GEO_CONTEXT_RENDER) {
        if (gPlayer1Controller->controllerData != NULL && gWarpTransition.isActive == 0) {
            gd_copy_p1_contpad(gPlayer1Controller->controllerData);
        }
        gfx = (Gfx *) PHYSICAL_TO_VIRTUAL(gdm_gettestdl(asGenerated->parameter));
#ifdef TARGET_PSP
        {
            int slot = asGenerated->parameter & 3;
            if (gfx != NULL && sGdPrevList[slot] != NULL && sGdPrevList[slot] != gfx && sGdPrevTimer[slot] + 1 == gGlobalTimer) {
                gGeoGeneratedListInterp = gd_interp_list(gfx, sGdPrevList[slot]);
            }
            sGdPrevList[slot] = gfx;
            sGdPrevTimer[slot] = gGlobalTimer;
        }
#endif
        D_8032C6A0 = gd_vblank;
        sfx = gd_sfx_to_play();
        play_menu_sounds(sfx);
    }
    return gfx;
}

static void toad_message_faded(void) {
    if (gCurrentObject->oDistanceToMario > 700.0f) {
        gCurrentObject->oToadMessageRecentlyTalked = 0;
    }
    if (gCurrentObject->oToadMessageRecentlyTalked == 0 && gCurrentObject->oDistanceToMario < 600.0f) {
        gCurrentObject->oToadMessageState = TOAD_MESSAGE_OPACIFYING;
    }
}

static void toad_message_opaque(void) {
    if (gCurrentObject->oDistanceToMario > 700.0f) {
        gCurrentObject->oToadMessageState = TOAD_MESSAGE_FADING;
    } else {
        if (gCurrentObject->oToadMessageRecentlyTalked == 0) {
            gCurrentObject->oInteractionSubtype = INT_SUBTYPE_NPC;
            if (gCurrentObject->oInteractStatus & INT_STATUS_INTERACTED) {
                gCurrentObject->oInteractStatus = 0;
                gCurrentObject->oToadMessageState = TOAD_MESSAGE_TALKING;
                play_toads_jingle();
            }
        }
    }
}

static void toad_message_talking(void) {
    if (cur_obj_update_dialog_with_cutscene(3, 1, CUTSCENE_DIALOG, gCurrentObject->oToadMessageDialogId)
        != 0) {
        gCurrentObject->oToadMessageRecentlyTalked = 1;
        gCurrentObject->oToadMessageState = TOAD_MESSAGE_FADING;
        switch (gCurrentObject->oToadMessageDialogId) {
            case TOAD_STAR_1_DIALOG:
                gCurrentObject->oToadMessageDialogId = TOAD_STAR_1_DIALOG_AFTER;
                bhv_spawn_star_no_level_exit(0);
                break;
            case TOAD_STAR_2_DIALOG:
                gCurrentObject->oToadMessageDialogId = TOAD_STAR_2_DIALOG_AFTER;
                bhv_spawn_star_no_level_exit(1);
                break;
            case TOAD_STAR_3_DIALOG:
                gCurrentObject->oToadMessageDialogId = TOAD_STAR_3_DIALOG_AFTER;
                bhv_spawn_star_no_level_exit(2);
                break;
        }
    }
}

static void toad_message_opacifying(void) {
    if ((gCurrentObject->oOpacity += 6) == 255) {
        gCurrentObject->oToadMessageState = TOAD_MESSAGE_OPAQUE;
    }
}

static void toad_message_fading(void) {
    if ((gCurrentObject->oOpacity -= 6) == 81) {
        gCurrentObject->oToadMessageState = TOAD_MESSAGE_FADED;
    }
}

void bhv_toad_message_loop(void) {
    if (gCurrentObject->header.gfx.node.flags & GRAPH_RENDER_ACTIVE) {
        gCurrentObject->oInteractionSubtype = 0;
        switch (gCurrentObject->oToadMessageState) {
            case TOAD_MESSAGE_FADED:
                toad_message_faded();
                break;
            case TOAD_MESSAGE_OPAQUE:
                toad_message_opaque();
                break;
            case TOAD_MESSAGE_OPACIFYING:
                toad_message_opacifying();
                break;
            case TOAD_MESSAGE_FADING:
                toad_message_fading();
                break;
            case TOAD_MESSAGE_TALKING:
                toad_message_talking();
                break;
        }
    }
}

void bhv_toad_message_init(void) {
    s32 saveFlags = save_file_get_flags();
    s32 starCount = save_file_get_total_star_count(gCurrSaveFileNum - 1, 0, 24);
    s32 dialogId = (gCurrentObject->oBehParams >> 24) & 0xFF;
    s32 enoughStars = TRUE;

    switch (dialogId) {
        case TOAD_STAR_1_DIALOG:
            enoughStars = (starCount >= TOAD_STAR_1_REQUIREMENT);
            if (saveFlags & (1 << 24)) {
                dialogId = TOAD_STAR_1_DIALOG_AFTER;
            }
            break;
        case TOAD_STAR_2_DIALOG:
            enoughStars = (starCount >= TOAD_STAR_2_REQUIREMENT);
            if (saveFlags & (1 << 25)) {
                dialogId = TOAD_STAR_2_DIALOG_AFTER;
            }
            break;
        case TOAD_STAR_3_DIALOG:
            enoughStars = (starCount >= TOAD_STAR_3_REQUIREMENT);
            if (saveFlags & (1 << 26)) {
                dialogId = TOAD_STAR_3_DIALOG_AFTER;
            }
            break;
    }
    if (enoughStars) {
        gCurrentObject->oToadMessageDialogId = dialogId;
        gCurrentObject->oToadMessageRecentlyTalked = 0;
        gCurrentObject->oToadMessageState = TOAD_MESSAGE_FADED;
        gCurrentObject->oOpacity = 81;
    } else {
        obj_mark_for_deletion(gCurrentObject);
    }
}

static void star_door_unlock_spawn_particles(s16 angleOffset) {
    struct Object *sparkleParticle = spawn_object(gCurrentObject, 0, bhvSparkleSpawn);

    sparkleParticle->oPosX +=
        100.0f * sins((gCurrentObject->oUnlockDoorStarTimer * 0x2800) + angleOffset);
    sparkleParticle->oPosZ +=
        100.0f * coss((gCurrentObject->oUnlockDoorStarTimer * 0x2800) + angleOffset);
    // Particles are spawned lower each frame
    sparkleParticle->oPosY -= gCurrentObject->oUnlockDoorStarTimer * 10.0f;
}

void bhv_unlock_door_star_init(void) {
    gCurrentObject->oUnlockDoorStarState = UNLOCK_DOOR_STAR_RISING;
    gCurrentObject->oUnlockDoorStarTimer = 0;
    gCurrentObject->oUnlockDoorStarYawVel = 0x1000;
    gCurrentObject->oPosX += 30.0f * sins(gMarioState->faceAngle[1] - 0x4000);
    gCurrentObject->oPosY += 160.0f;
    gCurrentObject->oPosZ += 30.0f * coss(gMarioState->faceAngle[1] - 0x4000);
    gCurrentObject->oMoveAngleYaw = 0x7800;
    obj_scale(gCurrentObject, 0.5f);
}

void bhv_unlock_door_star_loop(void) {
    UNUSED u8 unused1[4];
    s16 prevYaw = gCurrentObject->oMoveAngleYaw;
    UNUSED u8 unused2[4];

    // Speed up the star every frame
    if (gCurrentObject->oUnlockDoorStarYawVel < 0x2400) {
        gCurrentObject->oUnlockDoorStarYawVel += 0x60;
    }
    switch (gCurrentObject->oUnlockDoorStarState) {
        case UNLOCK_DOOR_STAR_RISING:
            gCurrentObject->oPosY += 3.4f; // Raise the star up in the air
            gCurrentObject->oMoveAngleYaw +=
                gCurrentObject->oUnlockDoorStarYawVel; // Apply yaw velocity
            obj_scale(gCurrentObject, gCurrentObject->oUnlockDoorStarTimer / 50.0f
                                             + 0.5f); // Scale the star to be bigger
            if (++gCurrentObject->oUnlockDoorStarTimer == 30) {
                gCurrentObject->oUnlockDoorStarTimer = 0;
                gCurrentObject->oUnlockDoorStarState++; // Sets state to UNLOCK_DOOR_STAR_WAITING
            }
            break;
        case UNLOCK_DOOR_STAR_WAITING:
            gCurrentObject->oMoveAngleYaw +=
                gCurrentObject->oUnlockDoorStarYawVel; // Apply yaw velocity
            if (++gCurrentObject->oUnlockDoorStarTimer == 30) {
                play_sound(SOUND_MENU_STAR_SOUND,
                           gCurrentObject->header.gfx.cameraToObject); // Play final sound
                cur_obj_hide();                                            // Hide the object
                gCurrentObject->oUnlockDoorStarTimer = 0;
                gCurrentObject
                    ->oUnlockDoorStarState++; // Sets state to UNLOCK_DOOR_STAR_SPAWNING_PARTICLES
            }
            break;
        case UNLOCK_DOOR_STAR_SPAWNING_PARTICLES:
            // Spawn two particles, opposite sides of the star.
            star_door_unlock_spawn_particles(0);
            star_door_unlock_spawn_particles(0x8000);
            if (gCurrentObject->oUnlockDoorStarTimer++ == 20) {
                gCurrentObject->oUnlockDoorStarTimer = 0;
                gCurrentObject->oUnlockDoorStarState++; // Sets state to UNLOCK_DOOR_STAR_DONE
            }
            break;
        case UNLOCK_DOOR_STAR_DONE: // The object stays loaded for an additional 50 frames so that the
                                    // sound doesn't immediately stop.
            if (gCurrentObject->oUnlockDoorStarTimer++ == 50) {
                obj_mark_for_deletion(gCurrentObject);
            }
            break;
    }
    // Checks if the angle has cycled back to 0.
    // This means that the code will execute when the star completes a full revolution.
    if (prevYaw > (s16) gCurrentObject->oMoveAngleYaw) {
        play_sound(
            SOUND_GENERAL_SHORT_STAR,
            gCurrentObject->header.gfx.cameraToObject); // Play a sound every time the star spins once
    }
}

/**
 * Generate a display list that sets the correct blend mode and color for mirror Mario.
 */
static Gfx *make_gfx_mario_alpha(struct GraphNodeGenerated *node, s16 alpha) {
    Gfx *gfx;
    Gfx *gfxHead = NULL;

    if (alpha == 255) {
        node->fnNode.node.flags = (node->fnNode.node.flags & 0xFF) | (LAYER_OPAQUE << 8);
        gfxHead = alloc_display_list(2 * sizeof(*gfxHead));
        gfx = gfxHead;
    } else {
        node->fnNode.node.flags = (node->fnNode.node.flags & 0xFF) | (LAYER_TRANSPARENT << 8);
        gfxHead = alloc_display_list(3 * sizeof(*gfxHead));
        gfx = gfxHead;
        gDPSetAlphaCompare(gfx++, G_AC_DITHER);
    }
    gDPSetEnvColor(gfx++, 255, 255, 255, alpha);
    gSPEndDisplayList(gfx);
    return gfxHead;
}

/**
 * Sets the correct blend mode and color for mirror Mario.
 */
Gfx *geo_mirror_mario_set_alpha(s32 callContext, struct GraphNode *node, UNUSED Mat4 *c) {
    UNUSED u8 unused1[4];
    Gfx *gfx = NULL;
    struct GraphNodeGenerated *asGenerated = (struct GraphNodeGenerated *) node;
    struct MarioBodyState *bodyState = BODY_STATE(asGenerated->parameter);
    s16 alpha;
    UNUSED u8 unused2[4];

    if (callContext == GEO_CONTEXT_RENDER) {
        alpha = (bodyState->modelState & 0x100) ? (bodyState->modelState & 0xFF) : 255;
        gfx = make_gfx_mario_alpha(asGenerated, alpha);
    }
    return gfx;
}

/**
 * Determines if Mario is standing or running for the level of detail of his model.
 * If Mario is standing still, he is always high poly. If he is running,
 * his level of detail depends on the distance to the camera.
 */
Gfx *geo_switch_mario_stand_run(s32 callContext, struct GraphNode *node, UNUSED Mat4 *mtx) {
    struct GraphNodeSwitchCase *switchCase = (struct GraphNodeSwitchCase *) node;
    struct MarioBodyState *bodyState = BODY_STATE(switchCase->numCases);

    if (callContext == GEO_CONTEXT_RENDER) {
        // assign result. 0 if moving, 1 if stationary.
        switchCase->selectedCase = ((bodyState->action & ACT_FLAG_STATIONARY) == FALSE);
    }
    return NULL;
}

/**
 * Geo node script that makes Mario blink
 */
Gfx *geo_switch_mario_eyes(s32 callContext, struct GraphNode *node, UNUSED Mat4 *c) {
    struct GraphNodeSwitchCase *switchCase = (struct GraphNodeSwitchCase *) node;
    struct MarioBodyState *bodyState = BODY_STATE(switchCase->numCases);
    s16 blinkFrame;

    if (callContext == GEO_CONTEXT_RENDER) {
        if (bodyState->eyeState == 0) {
            blinkFrame = ((switchCase->numCases * 32 + gAreaUpdateCounter) >> 1) & 0x1F;
            if (blinkFrame < 7) {
                switchCase->selectedCase = gMarioBlinkAnimation[blinkFrame];
            } else {
                switchCase->selectedCase = 0;
            }
        } else {
            switchCase->selectedCase = bodyState->eyeState - 1;
        }
    }
    return NULL;
}

/**
 * Makes Mario's upper body tilt depending on the rotation stored in his bodyState
 */
Gfx *geo_mario_tilt_torso(s32 callContext, struct GraphNode *node, UNUSED Mat4 *c) {
    struct GraphNodeGenerated *asGenerated = (struct GraphNodeGenerated *) node;
    struct MarioBodyState *bodyState = BODY_STATE(asGenerated->parameter);
    s32 action = bodyState->action;

    if (callContext == GEO_CONTEXT_RENDER) {
        struct GraphNodeRotation *rotNode = (struct GraphNodeRotation *) node->next;

        if (action != ACT_BUTT_SLIDE && action != ACT_HOLD_BUTT_SLIDE && action != ACT_WALKING
            && action != ACT_RIDING_SHELL_GROUND) {
            vec3s_copy(bodyState->torsoAngle, gVec3sZero);
        }
        rotNode->rotation[0] = bodyState->torsoAngle[1];
        rotNode->rotation[1] = bodyState->torsoAngle[2];
        rotNode->rotation[2] = bodyState->torsoAngle[0];
    }
    return NULL;
}

/**
 * Makes Mario's head rotate with the camera angle when in C-up mode
 */
Gfx *geo_mario_head_rotation(s32 callContext, struct GraphNode *node, UNUSED Mat4 *c) {
    struct GraphNodeGenerated *asGenerated = (struct GraphNodeGenerated *) node;
    struct MarioBodyState *bodyState = BODY_STATE(asGenerated->parameter);
    s32 action = bodyState->action;

    if (callContext == GEO_CONTEXT_RENDER) {
        struct GraphNodeRotation *rotNode = (struct GraphNodeRotation *) node->next;
        struct Camera *camera = gCurGraphNodeCamera->config.camera;

        if (camera->mode == CAMERA_MODE_C_UP && !NP_DRAWING_REMOTE()) {
            rotNode->rotation[0] = gPlayerCameraState->headRotation[1];
            rotNode->rotation[2] = gPlayerCameraState->headRotation[0];
#if defined(TARGET_PSP) && PSP_NETPLAY
        } else if (NP_DRAWING_REMOTE() && psp_np_game_remote_head_cam()) {
            /* the other player looks around in first person: the same two lines with its camera's head rotation (sent in headAngle) */
            rotNode->rotation[0] = bodyState->headAngle[1];
            rotNode->rotation[1] = 0;
            rotNode->rotation[2] = bodyState->headAngle[0];
#endif
        } else if (action & ACT_FLAG_WATER_OR_TEXT) {
            rotNode->rotation[0] = bodyState->headAngle[1];
            rotNode->rotation[1] = bodyState->headAngle[2];
            rotNode->rotation[2] = bodyState->headAngle[0];
        } else {
            vec3s_set(bodyState->headAngle, 0, 0, 0);
            vec3s_set(rotNode->rotation, 0, 0, 0);
        }
    }
    return NULL;
}

/**
 * Switch between hand models.
 * Possible options are described in the MarioHandGSCId enum.
 */
Gfx *geo_switch_mario_hand(s32 callContext, struct GraphNode *node, UNUSED Mat4 *c) {
    struct GraphNodeSwitchCase *switchCase = (struct GraphNodeSwitchCase *) node;
    struct MarioBodyState *bodyState = BODY_STATE(0);

    if (callContext == GEO_CONTEXT_RENDER) {
        if (bodyState->handState == MARIO_HAND_FISTS) {
            // switch between fists (0) and open (1)
            switchCase->selectedCase = ((bodyState->action & ACT_FLAG_SWIMMING_OR_FLYING) != 0);
        } else {
            if (switchCase->numCases == 0) {
                switchCase->selectedCase =
                    (bodyState->handState < 5) ? bodyState->handState : MARIO_HAND_OPEN;
            } else {
                switchCase->selectedCase =
                    (bodyState->handState < 2) ? bodyState->handState : MARIO_HAND_FISTS;
            }
        }
    }
    return NULL;
}

/**
 * Increase Mario's hand / foot size when he punches / kicks.
 * Since animation geo nodes only support rotation, this scaling animation
 * was scripted separately. The node with this script should be placed before
 * a scaling node containing the hand / foot geo layout.
 * ! Since the animation gets updated in GEO_CONTEXT_RENDER, drawing Mario multiple times
 * (such as in the mirror room) results in a faster and desynced punch / kick animation.
 */
Gfx *geo_mario_hand_foot_scaler(s32 callContext, struct GraphNode *node, UNUSED Mat4 *c) {
    static s16 sMarioAttackAnimCounter = 0;
    struct GraphNodeGenerated *asGenerated = (struct GraphNodeGenerated *) node;
    struct GraphNodeScale *scaleNode = (struct GraphNodeScale *) node->next;
    struct MarioBodyState *bodyState = BODY_STATE(0);

    if (callContext == GEO_CONTEXT_RENDER) {
        scaleNode->scale = 1.0f;
        if (asGenerated->parameter == bodyState->punchState >> 6) {
            if (sMarioAttackAnimCounter != gAreaUpdateCounter && (bodyState->punchState & 0x3F) > 0) {
                bodyState->punchState -= 1;
                sMarioAttackAnimCounter = gAreaUpdateCounter;
            }
            scaleNode->scale =
                gMarioAttackScaleAnimation[asGenerated->parameter * 6 + (bodyState->punchState & 0x3F)]
                / 10.0f;
        }
    }
    return NULL;
}

/**
 * Switch between normal cap, wing cap, vanish cap and metal cap.
 */
Gfx *geo_switch_mario_cap_effect(s32 callContext, struct GraphNode *node, UNUSED Mat4 *c) {
    struct GraphNodeSwitchCase *switchCase = (struct GraphNodeSwitchCase *) node;
    struct MarioBodyState *bodyState = BODY_STATE(switchCase->numCases);

    if (callContext == GEO_CONTEXT_RENDER) {
        switchCase->selectedCase = bodyState->modelState >> 8;
    }
    return NULL;
}

/**
 * Determine whether Mario's head is drawn with or without a cap on.
 * Also sets the visibility of the wing cap wings on or off.
 */
Gfx *geo_switch_mario_cap_on_off(s32 callContext, struct GraphNode *node, UNUSED Mat4 *c) {
    struct GraphNode *next = node->next;
    struct GraphNodeSwitchCase *switchCase = (struct GraphNodeSwitchCase *) node;
    struct MarioBodyState *bodyState = BODY_STATE(switchCase->numCases);

    if (callContext == GEO_CONTEXT_RENDER) {
        switchCase->selectedCase = bodyState->capState & 1;
        while (next != node) {
            if (next->type == GRAPH_NODE_TYPE_TRANSLATION_ROTATION) {
                if (bodyState->capState & 2) {
                    next->flags |= GRAPH_RENDER_ACTIVE;
                } else {
                    next->flags &= ~GRAPH_RENDER_ACTIVE;
                }
            }
            next = next->next;
        }
    }
    return NULL;
}

/**
 * Geo node script that makes the wings on Mario's wing cap flap.
 * Should be placed before a rotation node.
 */
Gfx *geo_mario_rotate_wing_cap_wings(s32 callContext, struct GraphNode *node, UNUSED Mat4 *c) {
    s16 rotX;
    struct GraphNodeGenerated *asGenerated = (struct GraphNodeGenerated *) node;

    if (callContext == GEO_CONTEXT_RENDER) {
        struct GraphNodeRotation *rotNode = (struct GraphNodeRotation *) node->next;

        if (BODY_STATE(asGenerated->parameter >> 1)->wingFlutter == FALSE) {
            rotX = (coss((gAreaUpdateCounter & 0xF) << 12) + 1.0f) * 4096.0f;
        } else {
            rotX = (coss((gAreaUpdateCounter & 7) << 13) + 1.0f) * 6144.0f;
        }
        if (!(asGenerated->parameter & 1)) {
            rotNode->rotation[0] = -rotX;
        } else {
            rotNode->rotation[0] = rotX;
        }
    }
    return NULL;
}

/**
 * Geo node that updates the held object node and the HOLP.
 */
Gfx *geo_switch_mario_hand_grab_pos(s32 callContext, struct GraphNode *b, Mat4 *mtx) {
    struct GraphNodeHeldObject *asHeldObj = (struct GraphNodeHeldObject *) b;
    Mat4 *curTransform = mtx;
    struct MarioState *marioState = &gMarioStates[asHeldObj->playerIndex];

    if (callContext == GEO_CONTEXT_RENDER) {
        struct Object *heldObj = marioState->heldObj;
        u32 action = marioState->action;
        asHeldObj->objNode = NULL;
#if defined(TARGET_PSP) && PSP_NETPLAY
        if (NP_DRAWING_REMOTE()) { /* the other player's model draws what that player carries, with its own grab position and action */
            heldObj = psp_np_game_remote_held();
            action = psp_np_game_remote_action();
        }
#endif
        if (heldObj != NULL) {
            asHeldObj->objNode = heldObj;
            switch (BODY_STATE(asHeldObj->playerIndex)->grabPos) {
                case GRAB_POS_LIGHT_OBJ:
                    if (action & ACT_FLAG_THROWING) {
                        vec3s_set(asHeldObj->translation, 50, 0, 0);
                    } else {
                        vec3s_set(asHeldObj->translation, 50, 0, 110);
                    }
                    break;
                case GRAB_POS_HEAVY_OBJ:
                    vec3s_set(asHeldObj->translation, 145, -173, 180);
                    break;
                case GRAB_POS_BOWSER:
                    vec3s_set(asHeldObj->translation, 80, -270, 1260);
                    break;
            }
        }
    } else if (callContext == GEO_CONTEXT_HELD_OBJ && !NP_DRAWING_REMOTE()) { /* (the other player's hands are not this Mario's HOLP) */
        // ! The HOLP is set here, which is why it only updates when the held object is drawn.
        // This is why it won't update during a pause buffered hitstun or when the camera is very far
        // away.
        get_pos_from_transform_mtx(marioState->marioBodyState->heldObjLastPosition, *curTransform,
                                   *gCurGraphNodeCamera->matrixPtr);
    }
    return NULL;
}

// X position of the mirror
#define MIRROR_X 4331.53f

/**
 * Geo node that creates a clone of Mario's geo node and updates it to becomes
 * a mirror image of the player.
 */
Gfx *geo_render_mirror_mario(s32 callContext, struct GraphNode *node, UNUSED Mat4 *c) {
    f32 mirroredX;
    struct Object *mario = gMarioStates->marioObj;

    switch (callContext) {
        case GEO_CONTEXT_CREATE:
            init_graph_node_object(NULL, &gMirrorMario, NULL, gVec3fZero, gVec3sZero, gVec3fOne);
            init_graph_node_object(NULL, &gMirrorRemote, NULL, gVec3fZero, gVec3sZero, gVec3fOne);
            break;
        case GEO_CONTEXT_AREA_LOAD:
            geo_add_child(node, &gMirrorMario.node);
            geo_add_child(node, &gMirrorRemote.node);
            break;
        case GEO_CONTEXT_AREA_UNLOAD:
            geo_remove_child(&gMirrorMario.node);
            geo_remove_child(&gMirrorRemote.node);
            /* The mirror room has two of these nodes, and both add the same reflections: the second one takes them from the first, whose child
             * pointer keeps naming them. With Mario's reflection alone that was harmless, but with two of them the first node's stale list no longer
             * came back to where it started once they were removed, and the walk over the area's nodes that follows (leaving the room through the
             * Snowman's Land painting) went round forever. Both reflections are left alone in their own ring, and this node with no children. */
            gMirrorMario.node.prev = gMirrorMario.node.next = &gMirrorMario.node;
            gMirrorRemote.node.prev = gMirrorRemote.node.next = &gMirrorRemote.node;
            node->children = NULL;
            break;
        case GEO_CONTEXT_RENDER:
            {
                /* the other player's reflection, made the same way from its model */
                struct Object *remote = psp_np_game_remote();
                if (remote != NULL && remote->header.gfx.sharedChild != NULL && remote->header.gfx.pos[0] > 1700.0f
                    && !(remote->header.gfx.node.flags & GRAPH_RENDER_INVISIBLE)) {
                    gMirrorRemote.sharedChild = remote->header.gfx.sharedChild;
                    gMirrorRemote.unk18 = remote->header.gfx.unk18;
                    vec3s_copy(gMirrorRemote.angle, remote->header.gfx.angle);
                    vec3f_copy(gMirrorRemote.pos, remote->header.gfx.pos);
                    vec3f_copy(gMirrorRemote.scale, remote->header.gfx.scale);
                    gMirrorRemote.unk38 = *(struct GraphNodeObject_sub *) &remote->header.gfx.unk38.animID;
                    gMirrorRemote.pos[0] = (MIRROR_X - gMirrorRemote.pos[0]) + MIRROR_X;
                    gMirrorRemote.angle[1] = -gMirrorRemote.angle[1];
                    gMirrorRemote.scale[0] *= -1.0f;
                    gMirrorRemote.node.flags |= GRAPH_RENDER_ACTIVE;
                } else {
                    gMirrorRemote.node.flags &= ~GRAPH_RENDER_ACTIVE;
                }
            }
            if (mario->header.gfx.pos[0] > 1700.0f) {
                // TODO: Is this a geo layout copy or a graph node copy?
                gMirrorMario.sharedChild = mario->header.gfx.sharedChild;
                gMirrorMario.unk18 = mario->header.gfx.unk18;
                vec3s_copy(gMirrorMario.angle, mario->header.gfx.angle);
                vec3f_copy(gMirrorMario.pos, mario->header.gfx.pos);
                vec3f_copy(gMirrorMario.scale, mario->header.gfx.scale);
                // FIXME: why does this set unk38, an inline struct, to a ptr to another one? wrong
                // GraphNode types again?
                gMirrorMario.unk38 = *(struct GraphNodeObject_sub *) &mario->header.gfx.unk38.animID;
                mirroredX = MIRROR_X - gMirrorMario.pos[0];
                gMirrorMario.pos[0] = mirroredX + MIRROR_X;
                gMirrorMario.angle[1] = -gMirrorMario.angle[1];
                gMirrorMario.scale[0] *= -1.0f;
                // FIXME: Why doesn't this match?
                // gMirrorMario.node.flags |= 1;
                ((s16 *) &gMirrorMario)[1] |= 1;
            } else {
                // FIXME: Why doesn't this match?
                // gMirrorMario.node.flags &= ~1;
                ((s16 *) &gMirrorMario)[1] &= ~1;
            }
            break;
    }
    return NULL;
}

/**
 * Since Mirror Mario has an x scale of -1, the mesh becomes inside out.
 * This node corrects that by changing the culling mode accordingly.
 */
Gfx *geo_mirror_mario_backface_culling(s32 callContext, struct GraphNode *node, UNUSED Mat4 *c) {
    struct GraphNodeGenerated *asGenerated = (struct GraphNodeGenerated *) node;
    Gfx *gfx = NULL;

    if (callContext == GEO_CONTEXT_RENDER && (gCurGraphNodeObject == &gMirrorMario || gCurGraphNodeObject == &gMirrorRemote)) {
        u32 layer;
        gfx = alloc_display_list(4 * sizeof(*gfx));

        /* bit 0: 0 = before the body, 1 = after it. Bits 2 and up (sm64coopdx's Luigi model): the layer this node is for, one node per layer, so the
         * culling is turned around in the translucent and alpha layers too (Mario's model only has the opaque one: its parameters are 0 and 1).
         * PSP: bit 0x8 marks the reflection for the renderer, which then also turns around the culling changes of the model's own materials (gfx_pc.c,
         * G_PSP_MIRROR): the extra characters turn back-face culling off and on again around their double-sided parts. */
        if ((asGenerated->parameter & 0x01) == 0) {
            gSPClearGeometryMode(&gfx[0], G_CULL_BACK);
            gSPSetGeometryMode(&gfx[1], G_CULL_FRONT);
#ifdef TARGET_PSP
            gSPSetGeometryMode(&gfx[2], 0x00000008);
#else
            gSPNoOp(&gfx[2]);
#endif
            gSPEndDisplayList(&gfx[3]);
        } else {
#ifdef TARGET_PSP
            gSPClearGeometryMode(&gfx[0], 0x00000008);
#else
            gSPNoOp(&gfx[0]);
#endif
            gSPClearGeometryMode(&gfx[1], G_CULL_FRONT);
            gSPSetGeometryMode(&gfx[2], G_CULL_BACK);
            gSPEndDisplayList(&gfx[3]);
        }
        layer = ((asGenerated->parameter & 0x02) == 2) ? LAYER_TRANSPARENT : LAYER_OPAQUE;
        if ((asGenerated->parameter & 0xFC) != 0) {
            layer = asGenerated->parameter >> 2;
        }
        asGenerated->fnNode.node.flags = (asGenerated->fnNode.node.flags & 0xFF) | (layer << 8);
    }
    return gfx;
}
