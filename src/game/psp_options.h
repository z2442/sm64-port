#ifndef PSP_OPTIONS_H
#define PSP_OPTIONS_H

/* PSP options menu (Video and Controls): opens with R on the pause screen (see psp_options.c).
 * The variables are read directly where they are needed. No menu value leaves the game worse than the original. */

#ifdef TARGET_PSP

/* Fps limit (30 / 60) and mode: 0 = "Keep FPS" (always tries for the limit; if the scene does not fit, the game runs slower),
 * 1 = "Keep Speed" (lowers the fps of the ticks that do not fit so the game keeps its speed) */
extern int gPspOptFpsCap;
int psp_opt_fps_cap(void); /* the limit in force (30 while online) */
int psp_opt_keep_speed(void); /* the pacing in force (always "Keep Speed" while online) */
extern int gPspOptKeepSpeed;
extern int gPspOptPipe;        /* Triple Buffer: 1 = presentation in a separate thread with 3 color buffers (see gfx_scegu.c) */
extern float gPspObjDistScale; /* multiplies the distance at which objects are deactivated (1.0 = original, never less) */
extern float gPspFarScale;     /* multiplies the camera's far plane (1.0 = original, never less) */
extern int gPspOptCullObj;     /* 0 = original object culling (horizontal only), 1 = also vertical (see obj_is_in_view) */
extern int gPspOptCamInvX;     /* Invert Horizontal Camera: C-Left / C-Right and the C-Up view's stick turn the other way (camera.c) */
extern int gPspOptCamInvY;     /* Invert Vertical Camera: up / down swapped in the C-Up view (camera.c) */
extern int gPspOptCamCenter;   /* Center Camera: the N64's L (Triangle) puts Lakitu's camera behind Mario (camera.c) */
extern int gPspOptCamSmooth;   /* Smooth C-Camera: holding C-Left / C-Right turns Lakitu's camera smoothly instead of in steps (camera.c) */
extern int gPspOptStickResp;   /* Stick Response: 0 = Original, 1 = Precise (the whole travel of the PSP's stick is used, controller_psp.c) */
extern int gPspClockWant;      /* CPU MHz requested (fixed at 333) */
extern unsigned int gPspOptChanges; /* changes made in the menu since the game started */

extern float gPspVolMusic;     /* music volume, 0.0 to 1.0 (1.0 = the original); applied by effects.c to the music players */
extern float gPspVolSfx;       /* sound effects volume, 0.0 to 1.0 */

/* Single settings file (graphics, audio and controls): configfile_load / configfile_save call it on the PSP. */
void psp_options_load_file(const char *filename);
void psp_options_save_file(const char *filename);

/* Called once per frame (render_fps): loads the options file the first time. */
void psp_options_poll(void);
/* Called at the start of render_pause_courses_and_castle(). Returns 1 while the menu is open (the normal pause must be skipped). */
int psp_options_pause_frame(int can_open);
int psp_options_pause_is_open(void); /* 1 = the Options menu is open on the pause screen */
/* the Options menu on the file select (SELECT): the same pages as the pause, plus Multiplayer (Host / Join with the list of rooms / Character) (see psp_options.c) */
void psp_options_fs_update(int can_open);    /* once per game tick of the file select: the buttons */
void psp_options_fs_draw(void);              /* once per drawn frame: the menu, or the SELECT hint */
int psp_options_fs_is_open(void);            /* 1 = the menu is open (the file select takes no input) */
void psp_options_fs_file_chosen(int fileNum); /* a file was picked: a pending "Host a Game" opens the room now */
int psp_options_fs_start(void);              /* a room was joined: the file to start the game with (0 = none) */
/* Called right after drawing the normal pause: writes "R Options" in a corner. */
void psp_options_pause_prompt(void);
void psp_options_home_notice(void); /* HOME with the TV active: buzz + notice at the bottom center (called every frame) */
/* Draws "SOUND: CPU/ME" at the bottom left if the "Show Sound CPU" option is on (called on both pauses). */
void psp_options_sound_info(void);

#endif

/* Menu object distances: PSP_OBJ_DIST(d) = d * "Object Distance" (100 % = the game's original value, never less). Used in ALL
 * the places in the game that hide an object for being far from Mario (behavior_script, collision models, set_object_visibility...). */
#ifdef TARGET_PSP
#define PSP_OBJ_DIST(d) ((d) * gPspObjDistScale)

/* Objects that the game only CREATES when Mario is near (goombas, chomp chain, rows of coins...): with Object Distance > 100 % they are created from
 * farther away. The game's object pool is 240 and if it fills up the game hangs, so the enlarged zone is only used if after creating
 * n objects at least 40 remain free (the important ones) or 100 (coins). Within the original distance they are always created, as before. */
int psp_objects_free(void);
int psp_spawn_headroom(int n);    /* important spawners (chain chomp, goombas, cannons...): at least 40 left free after creating n */
int psp_spawn_headroom_lo(int n); /* low priority spawners (coin lines): only with a comfortable pool (at least 100 left free) */
void psp_pool_update(void);  /* once per tick (update_objects): counts the free objects */
extern float gPspSpawnScale;   /* distance multiplier for the important spawners: Object Distance with a comfortable pool, goes down towards 1.0 when few are free */
extern float gPspSpawnScaleLo; /* same for low priority things (coins): starts going down earlier, so it is dropped first */
extern int gPspFreeMin;      /* minimum of free objects since the last read (the log prints and resets it) */
/* Distance at which a spawner unloads what it created. As the pool fills up the distance is NOT cut all at once: it goes down gradually from the
 * enlarged one to the original (psp_pool_update), so what is dropped first is what is FARTHEST and the nearby stays. */
#define PSP_SPAWN_DIST(d) ((d) * gPspSpawnScale)
static inline int psp_obj_near(float dist, float base, int n) {
    return dist < base || (dist < base * gPspSpawnScale && psp_spawn_headroom(n));
}
/* Same, for what matters least (coin lines): its distance starts going down with more free objects, so it is trimmed before the important ones. */
#define PSP_SPAWN_DIST_LO(d) ((d) * gPspSpawnScaleLo)
static inline int psp_obj_near_lo(float dist, float base, int n) {
    return dist < base || (dist < base * gPspSpawnScaleLo && psp_spawn_headroom_lo(n));
}
#else
#define PSP_OBJ_DIST(d) (d)
#define PSP_SPAWN_DIST(d) (d)
#define psp_obj_near(dist, base, n) ((dist) < (base))
#define PSP_SPAWN_DIST_LO(d) (d)
#define psp_obj_near_lo(dist, base, n) ((dist) < (base))
#endif


/* Gameplay page (sm64ex / SM64 Plus style extras; all Off by default, so the game stays vanilla). Each one costs 0 KB and no CPU.
 * psp_opt_gp(which) is the value in force: in a multiplayer room (also while it is starting) the room's rules decide instead, so
 * both consoles always play by the same rules: Stay in Level, Pause Anywhere and Skip Intro come from the host's rules, and
 * Exit Course Anytime, Keep Cap, No Fall Damage and Infinite Lives are the original game (0). Only the HUD options, which nobody else sees, are always this player's. */
enum {
    PSP_GP_STAR,      /* 0 the star ends the level (original), 1 stay in the level (in a room: the On Star Collection rule, 0 / 1 / 2) */
    PSP_GP_PAUSEANY,  /* START also pauses at doors, in fade-ins and in scenes like a star dance (sm64coopdx's Pause Anywhere) */
    PSP_GP_SKIPINTRO, /* no Lakitu opening and no Bowser message on a new file */
    PSP_GP_EXITANY,   /* "Exit Course" on the pause screen at any moment, not only standing still (SM64 Plus's Leave Any Time) */
    PSP_GP_KEEPCAP,   /* Klepto, Ukiki and the wind do not take the cap */
    PSP_GP_HUD43,     /* the HUD in the original 4:3 positions instead of at the edges of the 16:9 screen */
    /* The next four are ideas from SM64 Plus (MorsGames), written for this port: no code from it. */
    PSP_GP_NOFALL,    /* long falls do not hurt or stun (in a room: the original, 0) */
    PSP_GP_INFLIVES,  /* a death does not lower the lives (in a room: the original, 0) */
    PSP_GP_HPMETER,   /* the health meter stays on screen when full (local, like the 4:3 HUD) */
    PSP_GP_HIDEHUD,   /* no lives / coins / stars / keys / health / camera icon while playing (local) */
    /* Also ideas from SM64 Plus (MorsGames) and sm64coopdx, written for this port: no code from them. */
    PSP_GP_BOUNCE,    /* holding A when landing on an enemy bounces higher (in a room: the original, 0) */
    PSP_GP_HANG,      /* hanging from a ceiling needs no A held and moves faster (in a room: the original, 0) */
    PSP_GP_SWIM,      /* holding A keeps doing breaststrokes, as if A were tapped in time (in a room: the original, 0) */
    PSP_GP_SKIPACT,   /* a painting starts the first star not collected yet, with no act select (in a room: the original, 0) */
    PSP_GP_MOVESET,   /* Character Movesets: Luigi, the Toads, Wario and Waluigi move a bit differently (in a room: the host's rule) */
    PSP_GP_FASTTEXT   /* message boxes open, turn their pages and close faster (local, like the HUD options) */
};
#ifdef TARGET_PSP
int psp_opt_gp(int which);
#else
#define psp_opt_gp(which) 0
#endif

#endif
