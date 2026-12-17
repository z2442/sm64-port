#ifdef TARGET_PSP

/* PSP options menu (graphics, audio and controls).
 *
 * Designed like the sm64rt / sm64ex options menu: it opens with R on the pause screen (the pause stays in the background, darkened),
 * big title at the top, 4 options at a time with the selected one in red and its value below, arrows at the sides and a scroll bar.
 * Main page: Graphics / Audio / Controls. Text uses the same font as the game (the dialog one).
 * Input (always the PSP's PHYSICAL buttons, so that remapping the controls never leaves the menu unusable):
 * move: stick or D-pad up / down; change the value: left / right or X (cross); go back: square or circle; close: START or R.
 * The menus follow the controls set here: the game's A confirms and B goes back (A and B always have a button, never the same one).
 * In Controls, A on a button asks for "Press a button" and assigns the next button that is pressed (if another action was already using that button, they are swapped);
 * if nothing is pressed within about 5 s it is cancelled.
 * ALL settings (graphics, audio and controls) are saved in a single readable text file, sm64config.txt, when the menu is closed and when leaving the game;
 * they are loaded at startup (configfile_load asks psp_options_load_file for them). It can also be edited by hand. Old files (sm64config.txt with only
 * numeric controls + sm64_options.txt) are read and converted to the new format the first time. */

#include <ultra64.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <pspthreadman.h>
#include <pspiofilemgr.h>
#include <psppower.h>
#include <pspctrl.h>
#include <psprtc.h>

#include "sm64.h"
#include "pc/gfx/psp_texpack.h"
#include "audio/external.h"
#include "game_init.h"
#include "gfx_dimensions.h"
#include "ingame_menu.h"
#include "print.h"
#include "segment2.h"
#include "psp_options.h"
#include "save_file.h"
#include "sound_init.h"
#include "pc/fs_utils.h"
#include "pc/psp_me.h"
#include "pc/psp_dve.h"
#include "pc/psp_netplay.h"
#include "pc/configfile.h"

void create_dl_scale_matrix(s8 pushOp, f32 x, f32 y, f32 z); /* ingame_menu.c */
void shade_screen(void);                                      /* ingame_menu.c */
extern int gPspFpsLogOff;                                    /* game_init.c: in the final version always 1 (the performance log is off) */
void gfx_scegu_tv_request(int mode);
void gfx_scegu_tv_refresh(void);
void gfx_scegu_tv_area_refresh(void);
void gfx_scegu_tv_reconnect(void);
int gfx_scegu_tv_probation_left(void);
void gfx_scegu_tv_confirm(void);
void gfx_scegu_tv_cancel(void);
int gfx_scegu_tv_take_revert(void);
int gfx_scegu_tv_vbl_hz10(void);
void psp_options_save_file(const char *filename);                       /* gfx_scegu.c: applies the TV output (0 / 1 / 2) within a few frames */
extern u8 gRenderFPS;                                        /* game_init.c: FPS counter (and performance log) */
extern unsigned int gPspRawButtons;                          /* controller_psp.c: the PSP's physical buttons (PSP_CTRL_*) */
extern int gPspRawStickX, gPspRawStickY;                     /* controller_psp.c: physical stick, -128..127, up and right positive */

#define OPT_FILE "sm64_options.txt" /* old format (read only, to migrate) */
#define CTRL_FILE "sm64config.txt"  /* the single settings file (the same one pc_main.c uses, CONFIG_FILE) */

enum {
    OPT_FPSCAP,
    OPT_PACING,
    OPT_SHOWFPS,
    OPT_SOUNDCPU,
    OPT_OBJDIST,
    OPT_FARDIST,
    OPT_CULLOBJ,
    OPT_TVOUT,
    OPT_TVASPECT,
    OPT_TVAREA,  /* TV Width */
    OPT_TVAREAY, /* TV Height */
    OPT_TVSHIFT, /* TV Vertical Shift */
    OPT_NETCHAR, /* Character (Multiplayer page): the one this player plays as in a room (PSP_CHAR_*, sm64coopdx's characters) */
    OPT_TEXPACK, /* Texture Pack: uses the texpack folder next to the EBOOT, if there is one (psp_texpack.c) */
    OPT_SCREEN43, /* Screen Aspect (Graphics page): 16:9 (whole screen) / 4:3 (the N64's view with black bars; see gfx_scegu.c) */
    OPT_CAMINVX,  /* Invert Horizontal Camera (Controls page; an idea from SM64 Plus by MorsGames, written for this port, see camera.c) */
    OPT_CAMINVY,  /* Invert Vertical Camera (Controls page, as above) */
    OPT_CAMCENTER, /* Center Camera (Controls page; an idea from SM64 Plus by MorsGames, written for this port, see camera.c) */
    OPT_CAMSMOOTH, /* Smooth C-Camera (Controls page; SM64 Plus's Improved C-Button Camera idea, written for this port, see camera.c) */
    OPT_STICKRESP, /* Stick Response (Controls page): Original / Precise (see controller_psp.c) */
    OPT_GP_STAR,  /* Gameplay page (PSP_GP_*, all Off by default): Stay in Level After Star */
    OPT_GP_PAUSE, /* Pause Anywhere */
    OPT_GP_INTRO, /* Skip Intro Cutscene */
    OPT_GP_EXIT,  /* Exit Course Anytime */
    OPT_GP_CAP,   /* Keep Cap */
    OPT_GP_NOFALL, /* No Fall Damage (an idea from SM64 Plus by MorsGames, written for this port) */
    OPT_GP_LIVES,  /* Infinite Lives (SM64 Plus idea, as above) */
    OPT_GP_BOUNCE, /* Enemy Bouncing (SM64 Plus idea; solo only) */
    OPT_GP_HANG,   /* Improved Hanging (SM64 Plus idea; solo only) */
    OPT_GP_SWIM,   /* Improved Swimming (SM64 Plus idea; solo only) */
    OPT_GP_SKIPACT, /* Skip Act Select (SM64 Plus's Skip Mission Select idea; solo only) */
    OPT_GP_MOVESET, /* Character Movesets (an idea from sm64coopdx; in a room the host's rule PSP_NP_SET_MOVESETS) */
    OPT_GP_HUD43, /* 4:3 HUD (this and the rows after it are on the HUD page and only change this player's screen) */
    OPT_GP_HPBAR,  /* Always Show Health (SM64 Plus idea, as above) */
    OPT_GP_NOHUD,  /* Hide HUD (SM64 Plus idea, as above) */
    OPT_GP_FASTTEXT, /* Fast Text (HUD page, local): message boxes open, scroll and close faster */
    OPT_RESET,
    OPT_COUNT
};

/* Non-video rows (the indices start where the OPT_* end, so the arrays above do not change). */
#define NUM_BINDS 10
enum {
    ROW_VIDEO = OPT_COUNT, /* entry to the Graphics page (video) */
    ROW_AUDIO,             /* entry to the Audio page */
    ROW_CONTROLS,          /* entry to the Controls page */
    ROW_BIND0,             /* ROW_BIND0 .. ROW_BIND0 + NUM_BINDS - 1: one N64 button each */
    ROW_DEAD = ROW_BIND0 + NUM_BINDS,
    ROW_CTRLRESET,
    ROW_MUSIC,    /* music volume (0 to 100) */
    ROW_SFX,      /* sound effects volume (0 to 100) */
    ROW_SOUNDMODE, /* Stereo / Mono / Headset: the same setting as the file select menu */
    ROW_AUDRESET,
    ROW_TVPAGE,    /* entry to the TV page (inside Graphics); can only be entered with the video cable plugged in */
    ROW_TVRESET,   /* "Reset TV": leaves TV Aspect and TV Area at their defaults (does not touch TV Output or the rest of Graphics) */
    ROW_NETPAGE,   /* entry to the Multiplayer (WLAN) page (only when built with PSP_NETPLAY=1) */
    ROW_NETHOST,   /* Host a game */
    ROW_NETJOIN,   /* Join a game: searches for a room and joins the first one found */
    ROW_NETLEAVE,  /* Leave the room */
    ROW_NETRULES,  /* entry to the Room Rules page (read only: the host settings the room plays by) */
    ROW_RULE0,     /* ROW_RULE0 .. ROW_RULE0 + PSP_NP_SET_COUNT - 1: one rule each */
    ROW_EXITTITLE = ROW_RULE0 + PSP_NP_SET_COUNT, /* Exit to Title: back to Mario's head (the title screen), asks a second X first */
    ROW_GAMEPLAY,  /* entry to the Gameplay page */
    ROW_GPRESET,   /* Gameplay "Reset to Defaults": all Off */
    ROW_PACKS,     /* entry to the Packs page */
    ROW_PACK0,     /* ROW_PACK0 .. ROW_PACK0 + PACK_ROWS - 1: "Off" and each texture pack found (picks the Texture Pack setting) */
    ROW_DISPLAY = ROW_PACK0 + 17, /* entry to the Display page (PACK_ROWS, below) */
    ROW_DISPRESET, /* Display "Reset to Defaults" */
    ROW_SECSYS,    /* main list: System Settings (Audio, TV Output) */
    ROW_SECGAME,   /* main list: Game Settings (Graphics, Gameplay, HUD, Texture Packs) */
    ROW_HOSTOPEN,  /* Host a Game page (file select): "Open Room": back to the files, the room opens with the file picked */
    ROW_ROOM0,     /* ROW_ROOM0 .. ROW_ROOM0 + PSP_NP_MAX_ROOMS - 1: the rooms around (Join a Game page, file select) */
    ROW_ROOMSEARCH = ROW_ROOM0 + PSP_NP_MAX_ROOMS /* Join a Game page: look for rooms again */
};
typedef char psp_opt_rows_fit_u8[(ROW_ROOMSEARCH < 256) ? 1 : -1]; /* (the page lists hold rows as u8) */
#define PAGE_VIS 6 /* rows in view on a page (the main list shows all of its rows) */
#define PACK_ROWS 17 /* "Off" + the 16 packs psp_texpack.c lists at most (PSP_TEXPACK_MAX_PACKS) */
#define IS_PACK_ROW(row) ((row) >= ROW_PACK0 && (row) < ROW_PACK0 + PACK_ROWS)
#define OPT_IS_GP(row) ((row) >= OPT_GP_STAR && (row) <= OPT_GP_FASTTEXT)
#define OPT_IS_HUDOPT(row) ((row) >= OPT_GP_HUD43 && (row) <= OPT_GP_FASTTEXT) /* (local: a room's rules do not touch them) */

enum { PG_MAIN, PG_VIDEO, PG_AUDIO, PG_CTRL, PG_TV, PG_NET, PG_RULES, PG_GAMEPLAY, PG_PACKS, PG_DISPLAY, PG_HOST, PG_ROOMS, PG_COUNT };

/* The main list holds a few sections, as SM64 Plus's settings menu (System Settings / Game Config / Input Mapping): each section is one page or a
 * few pages that L / R go through (see sSec*, below). */
static const u8 sPgMain[] = { ROW_SECSYS, ROW_SECGAME, ROW_CONTROLS
#if PSP_NETPLAY
    , ROW_NETPAGE /* (only in a room: outside one, the page has nothing to do; rooms are hosted and joined from the file select) */
#endif
    , ROW_EXITTITLE
};
static const u8 sPgMainSolo[] = { ROW_SECSYS, ROW_SECGAME, ROW_CONTROLS, ROW_EXITTITLE }; /* (outside a room) */
/* The same menu opened with SELECT on the file select (sFsMode): there the Gameplay page can be changed (in the pause it is shown grey: the rules of a
 * game are picked before it starts) and rooms are hosted and joined. Hosting picks the room's rules before the room opens and joining shows them
 * read only, as sm64coopdx does (its Host menu has the server settings; a client only sees them). */
static const u8 sPgMainFs[] = { ROW_SECSYS, ROW_SECGAME, ROW_CONTROLS
#if PSP_NETPLAY
    , ROW_NETPAGE
#endif
};
static const u8 sPgNetFs[] = { ROW_NETHOST, ROW_NETJOIN, OPT_NETCHAR };
static int sFsMode;        /* the menu is open on the file select (SELECT), not on the pause */
static int sFsHostPending; /* Host a Game -> Open Room: the room opens when a file is picked */
static int sFsJoining;     /* a room of the list is being joined (the menu closes and the game starts when the host's save file is in) */
static int sFsStart;       /* a room was joined: the file the game starts with (psp_options_fs_start) */
static int sFsWaitRelease; /* the menu just closed: the file select takes no buttons until they are released */
static int sFsHsDirty;     /* a room rule changed: sm64config.txt is written when the Host page is left */
static int sFsWlan = 1, sFsWlanPoll; /* the WLAN switch is on (read every ~0.5 s while the file select runs) */
static PspNpRoom sFsRooms[PSP_NP_MAX_ROOMS];
static int sFsRoomCount, sFsBusy;
static u8 sPgRooms[PSP_NP_MAX_ROOMS + 1]; /* the rooms found and "Search Again": filled by psp_opt_page_rows */
static int sExitConfirm; /* Exit to Title was pressed once: a second X within a few seconds really exits */
/* (rooms are hosted and joined from the file select's Options menu (SELECT -> Multiplayer): here only the character and leaving the room are left) */
static const u8 sPgNet[] = { OPT_NETCHAR, ROW_NETRULES, ROW_NETLEAVE };
/* The room's rules, as sm64coopdx shows a client its server settings in the pause (greyed out there): here for both players and read only, since a
 * room keeps the rules its host chose on the file select (Host a Game) */
static const u8 sPgRules[] = { ROW_RULE0, ROW_RULE0 + 1, ROW_RULE0 + 2, ROW_RULE0 + 3, ROW_RULE0 + 4, ROW_RULE0 + 5, ROW_RULE0 + 6, ROW_RULE0 + 7 };
/* Host a Game (file select): "Open Room" first, so X twice hosts with the last rules, then every rule, which only this page changes */
static const u8 sPgHost[] = { ROW_HOSTOPEN, ROW_RULE0, ROW_RULE0 + 1, ROW_RULE0 + 2, ROW_RULE0 + 3, ROW_RULE0 + 4, ROW_RULE0 + 5, ROW_RULE0 + 6, ROW_RULE0 + 7 };
/* In SM64 Plus's order: its Gameplay rules (Improved Swimming, Improved Hanging, Enemy Bouncing, No Fall Damage, Leave Any Time), the rules of this port
 * (Keep Cap, and Pause Anywhere and Character Movesets from sm64coopdx), its Progression (Stay in Course, Skip Mission Select, Skip Cutscenes), then its
 * Bonus Modes (Infinite Lives). */
static const u8 sPgGameplay[] = { OPT_GP_SWIM, OPT_GP_HANG, OPT_GP_BOUNCE, OPT_GP_NOFALL, OPT_GP_EXIT, OPT_GP_CAP, OPT_GP_PAUSE, OPT_GP_MOVESET,
                                  OPT_GP_STAR, OPT_GP_SKIPACT, OPT_GP_INTRO, OPT_GP_LIVES, ROW_GPRESET }; /* (4:3 HUD: Display) */
static const u8 sPgAudio[] = { ROW_MUSIC, ROW_SFX, ROW_SOUNDMODE, OPT_SOUNDCPU, ROW_AUDRESET }; /* (Show Sound CPU was in Graphics) */
static const u8 sPgVideo[] = { OPT_FPSCAP, OPT_PACING, OPT_OBJDIST, OPT_FARDIST, OPT_CULLOBJ, OPT_SCREEN43, OPT_RESET }; /* (Texture Pack: its own page) */
/* the HUD page: what is drawn over the game (the HUD and the counter) */
static const u8 sPgDisplay[] = { OPT_GP_HUD43, OPT_GP_HPBAR, OPT_GP_NOHUD, OPT_GP_FASTTEXT, OPT_SHOWFPS, ROW_DISPRESET };
static u8 sPgPacks[PACK_ROWS]; /* "Off" and the packs found: filled by psp_opt_page_rows */
/* The sections of the main list and the pages L and R go through inside each one, in this order (they stop at the first and last page, as SM64
 * Plus's pages do). The Room Rules page is inside Multiplayer (B goes back to it). */
static const u8 sSecSys[] = { PG_AUDIO, PG_TV };
static const u8 sSecGame[] = { PG_VIDEO, PG_GAMEPLAY, PG_DISPLAY, PG_PACKS };
static const u8 sSecCtrl[] = { PG_CTRL };
static const u8 sSecNet[] = { PG_NET };
static const u8 sPgTv[] = { OPT_TVOUT, OPT_TVASPECT, OPT_TVAREA, OPT_TVAREAY, OPT_TVSHIFT, ROW_TVRESET };
static const u8 sPgCtrl[] = { ROW_BIND0, ROW_BIND0 + 1, ROW_BIND0 + 2, ROW_BIND0 + 3, ROW_BIND0 + 4, ROW_BIND0 + 5, ROW_BIND0 + 6,
                              ROW_BIND0 + 7, ROW_BIND0 + 8, ROW_BIND0 + 9, ROW_DEAD, OPT_STICKRESP, OPT_CAMINVX, OPT_CAMINVY,
                              OPT_CAMCENTER, OPT_CAMSMOOTH, ROW_CTRLRESET };
/* The titles (sTrTitle, below) use the HUD's color font: in the US version only the letters A-I, K-P, R-U, W, Y exist (no J, Q, V, X or Z;
 * in the European one J, Q and X are missing) and a missing letter hangs the drawing; that is why the video page is called "Graphics" and not "Video", and the titles in
 * French and German only use letters that exist. */

/* N64 buttons and their default assignment on the PSP (the same as in configfile.c / controller_psp.c). */
static const struct { const char *name; unsigned int *mask; unsigned int def; } sBind[NUM_BINDS] = {
    { "A Button", &configKeyA, PSP_CTRL_CROSS },
    { "B Button", &configKeyB, PSP_CTRL_SQUARE },
    { "Start", &configKeyStart, PSP_CTRL_START },
    { "L Trigger", &configKeyL, PSP_CTRL_TRIANGLE },
    { "R Trigger", &configKeyR, PSP_CTRL_RTRIGGER },
    { "Z Trigger", &configKeyZ, PSP_CTRL_CIRCLE | PSP_CTRL_LTRIGGER },
    { "C-Up", &configKeyCUp, PSP_CTRL_UP },
    { "C-Down", &configKeyCDown, PSP_CTRL_DOWN },
    { "C-Left", &configKeyCLeft, PSP_CTRL_LEFT },
    { "C-Right", &configKeyCRight, PSP_CTRL_RIGHT },
};
#define DEAD_DEF 32 /* default stick dead zone (the one from configfile.c) */
#define DEAD_MAX 80

/* Physical buttons that can be assigned (in this order one is preferred if several are pressed at once). */
static const struct { const char *name; unsigned int mask; } sPhys[] = {
    { "Cross", PSP_CTRL_CROSS },     { "Circle", PSP_CTRL_CIRCLE }, { "Square", PSP_CTRL_SQUARE },   { "Triangle", PSP_CTRL_TRIANGLE },
    { "L Trig", PSP_CTRL_LTRIGGER }, { "R Trig", PSP_CTRL_RTRIGGER }, { "Select", PSP_CTRL_SELECT }, { "Start", PSP_CTRL_START },
    { "D-Up", PSP_CTRL_UP },         { "D-Down", PSP_CTRL_DOWN },    { "D-Left", PSP_CTRL_LEFT },     { "D-Right", PSP_CTRL_RIGHT },
};
#define NUM_PHYS ((int) (sizeof(sPhys) / sizeof(sPhys[0])))
#define BINDABLE (PSP_CTRL_CROSS | PSP_CTRL_CIRCLE | PSP_CTRL_SQUARE | PSP_CTRL_TRIANGLE | PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER | PSP_CTRL_SELECT \
                  | PSP_CTRL_START | PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT)
#define CAPTURE_TICKS 150 /* ~5 s at 30 ticks per second */

/* Menu rule: no value leaves the game below how it looks on the N64. The distance rows start at 100 % (the original) and
 * only go up; the rest (fps limit, pacing, counter) does not change what is drawn. */
int gPspOptFpsCap = 60;   /* fps limit: 30 / 60 (the chosen value; psp_opt_fps_cap() is the one in force) */
int gPspOptPipe = 1;      /* Triple Buffer: the CPU starts the next frame without waiting for the previous one to reach the screen (gfx_scegu.c) */
int gPspOptKeepSpeed = 0; /* 0 = "Keep FPS": always tries for the limit (if it does not fit, the game runs slower); 1 = "Keep Speed": lowers the fps so as not to lose speed */
float gPspObjDistScale = 1.5f; /* multiplies the distance at which objects are deactivated (>= 1.0); default 150 % */
float gPspFarScale = 1.5f;     /* multiplies the camera's far plane (>= 1.0); default 150 % */
int gPspOptScreen43 = 0;       /* Screen Aspect: 0 = 16:9 (default, the whole screen), 1 = 4:3 (read by gfx_scegu.c; the TV uses TV Aspect) */
int gPspOptTvAspect = 1;       /* TV Aspect: 0 = 4:3 (16:9 image with bars), 1 = 16:9 (fills the TV frame) */
int gPspOptTvArea = 100;       /* TV Width: percentage of the TV frame's WIDTH that the image takes (60 to 100); the rest stays black, for TVs that crop the edges */
int gPspOptTvAreaY = 100;      /* TV Height: the same for the HEIGHT (60 to 100) */
int gPspOptTvShiftY = 0;       /* TV Vertical Shift: lines (of 480) that the image goes down inside the TV frame; negative = up (-60 to 60) */
int gPspOptTv = 0;             /* TV Output (psp_dve.h): 0 Off / 1 240p / 2 480i / 3 480p; applied immediately */
int gPspOptCullObj = 1;        /* 0 = original object culling (horizontal only), 1 = vertical too (default) */
int gPspOptCamInvX = 0;        /* Invert Horizontal Camera: 0 = original (default) (read by camera.c) */
int gPspOptCamInvY = 0;        /* Invert Vertical Camera: 0 = original (default) (read by camera.c) */
int gPspOptCamCenter = 0;      /* Center Camera: 0 = off (default) (read by camera.c) */
int gPspOptCamSmooth = 0;      /* Smooth C-Camera: 0 = off (default) (read by camera.c) */
int gPspOptStickResp = 0;      /* Stick Response: 0 = Original (default), 1 = Precise (read by controller_psp.c) */
float gPspVolMusic = 1.0f;     /* music volume, 0.0 to 1.0 (1.0 = the game's original); read by effects.c */
float gPspVolSfx = 1.0f;       /* sound effects volume, 0.0 to 1.0 */
int gPspOptHud43 = 0;          /* 4:3 HUD (Gameplay page): read by hud.c */
int gPspClockWant = 333;       /* fixed CPU clock (no longer an option): requested by gfx_psp.c at boot */
unsigned int gPspOptChanges;   /* how many times an option was changed (read by the performance log) */


/* Each row has its values from lowest to highest (right = more), and sDef is the index of the default value. */
static const char *const sFpsTxt[2] = { "30", "60" };
/* the characters (sm64coopdx's, in its order: PSP_CHAR_*) */
static const char *const sCharTxt[PSP_CHAR_COUNT] = { "Mario", "Luigi", "Blue Toad", "Yellow Toad", "Waluigi", "Wario" }; /* (two Toads in place of the red one) */
static const int sFpsCap[2] = { 30, 60 };
static const char *const sPacingTxt[2] = { "Keep FPS", "Keep Speed" };
static const char *const sOnOffTxt[2] = { "Off", "On" };
static const char *const sFpsCtrTxt[2] = { "Off", "On" };
/* Object Distance and Far Distance: from 100 % (the original) to 300 %. (The "Unlimited" option was removed: it broke things.) The objects' depth limit is
 * 20000 * scale and must not exceed 65536 (see obj_is_in_view): at 300 % it ends up at 60000. */
static const char *const sObjTxt[5] = { "100%", "150%", "200%", "250%", "300%" };
static const float sObjScale[5] = { 1.0f, 1.5f, 2.0f, 2.5f, 3.0f };
static const char *const sFarTxt[5] = { "100%", "150%", "200%", "250%", "300%" };
static const float sFarScale[5] = { 1.0f, 1.5f, 2.0f, 2.5f, 3.0f }; /* camera far plane; the level of detail is always the maximum */
#define DIST_ROW_MAX 4 /* index of the highest value of the distance rows (300 %) */
static const char *const sCullTxt[2] = { "Original", "Vertical" };
static const char *const sStickTxt[2] = { "Original", "Precise" };

static const char *const sTvTxt[4] = { "Off", "240p", "480i", "480p" };
static const char *const sTvAspTxt[2] = { "4:3", "16:9" };
static const char *const sScrAspTxt[2] = { "16:9", "4:3" };
#define TV_SHIFT_MAX 60 /* value i of the row is i - TV_SHIFT_MAX lines */
static const char *const sTvShiftTxt[121] = { "-60","-59","-58","-57","-56","-55","-54","-53","-52","-51","-50","-49","-48","-47","-46","-45","-44","-43","-42","-41","-40","-39","-38","-37","-36","-35","-34","-33","-32","-31","-30","-29","-28","-27","-26","-25","-24","-23","-22","-21","-20","-19","-18","-17","-16","-15","-14","-13","-12","-11","-10","-9","-8","-7","-6","-5","-4","-3","-2","-1","0","1","2","3","4","5","6","7","8","9","10","11","12","13","14","15","16","17","18","19","20","21","22","23","24","25","26","27","28","29","30","31","32","33","34","35","36","37","38","39","40","41","42","43","44","45","46","47","48","49","50","51","52","53","54","55","56","57","58","59","60" };
#define TV_AREA_MIN 60 /* value i of the row is TV_AREA_MIN + i percent */
static const char *const sTvAreaTxt[41] = { "60%","61%","62%","63%","64%","65%","66%","67%","68%","69%","70%","71%","72%","73%","74%","75%","76%","77%","78%","79%","80%","81%","82%","83%","84%","85%","86%","87%","88%","89%","90%","91%","92%","93%","94%","95%","96%","97%","98%","99%","100%" };
static int sCount[OPT_COUNT] = { /* (Texture Pack: 1 + the packs found, see psp_opt_texpacks) */ 2, 2, 2, 2, 5, 5, 2, 4, 2, 41, 41, 121, PSP_CHAR_COUNT, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 0 };

/* The Texture Pack choices: "Off" and the packs found (psp_texpack.c); sets how many there are. */
static const char *const *psp_opt_texpacks(void) {
    const char *const *names;
    sCount[OPT_TEXPACK] = psp_texpack_list(&names);
    return names;
}

static const int sDef[OPT_COUNT] = { 1, 0, 0, 0, 1, 1, 1, 0, 1, 40, 40, 60, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }; /* 60 fps, Keep FPS, counter Off, Object / Far Distance 150 %, culling Vertical */

static int sVal[OPT_COUNT] = { 1, 0, 0, 0, 1, 1, 1, 0, 1, 40, 40, 60, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }; /* index chosen in each row */
#define VOL_STEP 5 /* the menu raises / lowers the volume in steps of 5 */
static int sMusic = 100; /* 0 a 100 */
static int sSfx = 100;
static int sInit;
static int sOpen;
static int sSel;
static int sScroll;
static int sPage;           /* PG_MAIN / PG_VIDEO / PG_AUDIO / PG_CTRL / PG_TV */
static int sCapture = -1;   /* index (0..NUM_BINDS-1) of the button waiting for a physical button, -1 = none */
static int sCaptureTimer;
static int sWaitRelease;    /* after assigning: ignore everything until the buttons are released (the mapping just changed) */
static unsigned int sPrevRaw;
static int sJustOpened;
static int sPrevX, sPrevY, sTimeX, sTimeY;

/* Menu animations (the same kind SM64 Plus's menu has; written for this menu, counted in game frames, 30 per second): the menu slides in from
 * the bottom when it opens, a page slides in from the side L / R come from and from below / above when entering / leaving a section, the cursor
 * bar glides and pulses, the rows scroll smoothly, the arrows bob, a changed value wiggles and a row or title that can't change shakes. */
static u32 sAnimT;          /* frames drawn */
static f32 sAnimX, sAnimY;  /* offset of the whole page (slides to 0) */
static f32 sBarF;           /* the cursor bar's row, gliding to sSel */
static f32 sScrollF;        /* the first row in view, gliding to sScroll */
static f32 sValShake;       /* the selected value changed: 1, then fades */
static f32 sRowShake;       /* the selected row could not change: 1, then fades */
static f32 sTitleShake;     /* L / R at the first / last page: 1, then fades */
static u8 sTextA = 255;     /* alpha of the menu's texts and boxes (fades in with a slide) */
static u8 sAnimFade;        /* the slide fades in (a page); 0 = the menu opening, which slides in whole */
#define ANIM_SLIDE_OPEN 150.0f /* px: the menu comes from this far below when it opens */
#define ANIM_SLIDE_SEC 36.0f   /* px: a section / the main list comes from this far below / above */
#define ANIM_SLIDE_TAB 56.0f   /* px: a page comes from this far right / left (R / L) */
static void psp_opt_anim_snap(void) {
    sBarF = (f32) sSel;
    sScrollF = (f32) sScroll;
    sValShake = sRowShake = sTitleShake = 0.0f;
}

static void psp_opt_apply(void) {
    gPspOptFpsCap = sFpsCap[sVal[OPT_FPSCAP]];
    gPspOptKeepSpeed = sVal[OPT_PACING];
    gPspOptPipe = 1; /* Triple Buffer: always on (no longer an option) */
    gPspObjDistScale = sObjScale[sVal[OPT_OBJDIST]];
    gPspFarScale = sFarScale[sVal[OPT_FARDIST]];
    gPspOptCullObj = sVal[OPT_CULLOBJ];
    gPspOptCamInvX = sVal[OPT_CAMINVX];
    gPspOptCamInvY = sVal[OPT_CAMINVY];
    gPspOptCamCenter = sVal[OPT_CAMCENTER];
    gPspOptCamSmooth = sVal[OPT_CAMSMOOTH];
    gPspOptStickResp = sVal[OPT_STICKRESP];
    psp_texpack_select(sVal[OPT_TEXPACK]); /* (the textures are made again at the next frame, if it changed) */
    gPspOptTv = sVal[OPT_TVOUT];
    gPspOptTvAspect = sVal[OPT_TVASPECT];
    gPspOptScreen43 = sVal[OPT_SCREEN43];
    gPspOptTvArea = TV_AREA_MIN + sVal[OPT_TVAREA];
    gPspOptTvAreaY = TV_AREA_MIN + sVal[OPT_TVAREAY];
    gPspOptTvShiftY = sVal[OPT_TVSHIFT] - TV_SHIFT_MAX;
    gPspVolMusic = (float) sMusic * 0.01f;
    gPspVolSfx = (float) sSfx * 0.01f;
    /* "FPS Counter": 0 = off, 1 = on-screen counter. No file log (final version). */
    gRenderFPS = sVal[OPT_SHOWFPS] ? 1 : 0;
    gPspFpsLogOff = 1;
    gPspOptHud43 = sVal[OPT_GP_HUD43];
}

/* Is a multiplayer room on (or starting)? Then its rules decide instead of the Gameplay page (the same test psp_np_room_setting makes). */
static int psp_opt_room_rules(void) {
    return psp_netplay_in_room() || psp_netplay_state() == PSP_NP_STARTING;
}

int psp_opt_gp(int which) {
    const int room = psp_opt_room_rules();
    switch (which) {
        case PSP_GP_STAR: return room ? psp_np_room_setting(PSP_NP_SET_STAR) : sVal[OPT_GP_STAR];
        case PSP_GP_PAUSEANY: return room ? psp_np_room_setting(PSP_NP_SET_PAUSEANY) : sVal[OPT_GP_PAUSE];
        case PSP_GP_SKIPINTRO: return room ? psp_np_room_setting(PSP_NP_SET_SKIPINTRO) : sVal[OPT_GP_INTRO];
        case PSP_GP_EXITANY: return room ? 0 : sVal[OPT_GP_EXIT]; /* (in a room: the original, plus the room's own exit while linked, see ingame_menu.c) */
        case PSP_GP_KEEPCAP: return room ? 0 : sVal[OPT_GP_CAP];  /* (in a room the cap must go the same way on both consoles) */
        case PSP_GP_NOFALL: return room ? 0 : sVal[OPT_GP_NOFALL];     /* (in a room both consoles play the original game) */
        case PSP_GP_INFLIVES: return room ? 0 : sVal[OPT_GP_LIVES];
        case PSP_GP_HUD43: return sVal[OPT_GP_HUD43];
        case PSP_GP_HPMETER: return sVal[OPT_GP_HPBAR];
        case PSP_GP_HIDEHUD: return sVal[OPT_GP_NOHUD];
        case PSP_GP_FASTTEXT: return sVal[OPT_GP_FASTTEXT];
        /* (solo only: in a room both consoles play the original moves, so what each one simulates matches what the other expects) */
        case PSP_GP_BOUNCE: return room ? 0 : sVal[OPT_GP_BOUNCE];
        case PSP_GP_HANG: return room ? 0 : sVal[OPT_GP_HANG];
        case PSP_GP_SWIM: return room ? 0 : sVal[OPT_GP_SWIM];
        case PSP_GP_SKIPACT: return room ? 0 : sVal[OPT_GP_SKIPACT]; /* (in a room the act is the host's pick, as the star select is) */
#if PSP_NETPLAY
        case PSP_GP_MOVESET: return room ? psp_np_room_setting(PSP_NP_SET_MOVESETS) : sVal[OPT_GP_MOVESET];
#else
        case PSP_GP_MOVESET: return sVal[OPT_GP_MOVESET];
#endif
        default: return 0;
    }
}

/* OLD options file: "SM64OPT 7" and then one "key value" line per option (missing or unrecognized ones keep their default
 * value, so options can be added without invalidating the file). From versions 2 to 5 only FPS Limit and Frame Pacing are read: Object Distance,
 * Far Distance and Object Culling take the new defaults (150 % / 150 % / Vertical), and Triple Buffer and CPU Clock are no longer options. */
static const struct { const char *key; int row; } sSaveKeys[] = {
    { "fps", OPT_FPSCAP }, { "pace", OPT_PACING }, { "scpu", OPT_SOUNDCPU }, { "obj", OPT_OBJDIST }, { "farp", OPT_FARDIST }, { "cull", OPT_CULLOBJ },
};
#define SAVE_KEYS ((int) (sizeof(sSaveKeys) / sizeof(sSaveKeys[0])))

/* value from an earlier version (up to 5) -> current index (-1 = not read, the default value stays) */
static int psp_opt_from_old(int row, int v) {
    switch (row) {
        case OPT_FPSCAP: /* before 30 / 40 / 45 / 50 / 60: now 30 / 60 */
            return (v >= 2) ? 1 : 0;
        case OPT_PACING:
            return v;
        default:
            return -1;
    }
}

/* Reads the OLD options file (sm64_options.txt) to migrate the settings the first time. */
static void psp_opt_load_legacy(void) {
    char path[FS_MAX_PATH];
    FILE *f;
    int ver = 0, i;

    fs_resolve_path(path, sizeof(path), OPT_FILE);
    f = fopen(path, "r");
    if (f == NULL) {
        return;
    }
    if (fscanf(f, "SM64OPT %d", &ver) == 1) {
        if (ver == 2) {
            int v[7] = { 0 };
            static const int rows[7] = { OPT_FPSCAP, OPT_PACING, -1, -1, -1, -1, -1 }; /* the rest is no longer read */
            if (fscanf(f, "%d %d %d %d %d %d %d", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6]) == 7) {
                for (i = 0; i < 7; i++) {
                    const int nv = (rows[i] < 0) ? -1 : psp_opt_from_old(rows[i], v[i]);
                    if (nv >= 0 && nv < sCount[rows[i]]) {
                        sVal[rows[i]] = nv;
                    }
                }
            }
        } else if (ver >= 3 && ver <= 7) {
            char key[16];
            int val;
            while (fscanf(f, "%15s %d", key, &val) == 2) {
                for (i = 0; i < SAVE_KEYS; i++) {
                    if (strcmp(key, sSaveKeys[i].key) == 0) {
                        int nv = (ver <= 5) ? psp_opt_from_old(sSaveKeys[i].row, val) : val;
                        /* version 6: Object / Far Distance did not have 250 % (300 % and Unlimited were indices 3 and 4) */
                        if (ver == 6 && (sSaveKeys[i].row == OPT_OBJDIST || sSaveKeys[i].row == OPT_FARDIST) && val >= 3) {
                            nv = val + 1;
                        }
                        /* "Unlimited" (no longer exists) becomes 300 % */
                        if ((sSaveKeys[i].row == OPT_OBJDIST || sSaveKeys[i].row == OPT_FARDIST) && nv > DIST_ROW_MAX && nv <= 5) {
                            nv = DIST_ROW_MAX;
                        }
                        if (nv >= 0 && nv < sCount[sSaveKeys[i].row]) {
                            sVal[sSaveKeys[i].row] = nv;
                        }
                    }
                }
            }
        }
    }
    fclose(f);
}

void psp_options_poll(void) {
    if (!sInit) {
        psp_options_load_file(CTRL_FILE); /* normally configfile_load already did it at boot */
    }
}

/* Repeats the movement while the stick / D-pad is held: first it waits ~8 ticks and then advances every 3. */
static int psp_opt_repeat(int cur, int *prev, int *timer) {
    if (cur == 0) {
        *prev = 0;
        *timer = 0;
        return 0;
    }
    if (cur != *prev) {
        *prev = cur;
        *timer = 0;
        return cur;
    }
    (*timer)++;
    if (*timer >= 8 && ((*timer - 8) % 3) == 0) {
        return cur;
    }
    return 0;
}

/* Moves a list cursor (every menu of the port: the options pages and the file select's Options menu). Greyed-out rows are not skipped: the cursor
 * can stand on them (changing them buzzes). It stops at the first and last rows. Returns the new row, -1 = no move. */
static int psp_opt_nav_vis(int sel, int dy, int n, int *scroll, int vis) {
    int ns;
    if (dy == 0 || n <= 0) {
        return -1;
    }
    ns = sel + dy;
    if (ns < 0 || ns >= n) {
        return -1; /* (no wrap-around: it stops at the first / last row) */
    }
    if (scroll != NULL) {
        if (ns < *scroll) {
            *scroll = ns;
        } else if (ns > *scroll + vis - 1) {
            *scroll = ns - (vis - 1);
        }
    }
    return ns;
}

/* "Cross", "Circle/L Trig"... (an N64 button can have several physical buttons, e.g. Z by default) */
static void psp_opt_mask_text(unsigned int mask, char *out, int max) {
    int i, n = 0;
    out[0] = '\0';
    for (i = 0; i < NUM_PHYS; i++) {
        if (mask & sPhys[i].mask) {
            n += snprintf(out + n, max - n, "%s%s", n ? "/" : "", sPhys[i].name);
            if (n >= max - 1) {
                return;
            }
        }
    }
    if (n == 0) {
        snprintf(out, max, "None");
    }
}

/* Same as psp_opt_mask_text but with the names in the menu's language (to display on screen; the file always uses the English ones) */
static void psp_opt_mask_disp(unsigned int mask, char *out, int max);
static const char *psp_opt_phys_disp(int i);

/* Sound mode (0 Stereo, 1 Mono, 2 Headset): same indices as the file select menu. Applied instantly; saving is done on close. */
static int sSndMode = 0;
static int sSndDirty = 0;
static void psp_opt_set_sound_mode(int mode) {
    if (mode != sSndMode) {
        sSndMode = mode;
        set_sound_mode((u16) mode);
        sSndDirty = 1;
    }
}

/* ------------------------------------------------------------------------------------------------------------------------------------------
 * Menu language. It is chosen automatically, according to the game version: US = English; EU = the language chosen in the game (English / French / German);
 * JP and Shindou = Japanese (kana only: the game's font has no kanji). Texts are in UTF-8 and psp_opt_str() converts them to the text codes of
 * each version. The sm64config.txt file always keeps using the English names (the tables above take care of that).
 * ------------------------------------------------------------------------------------------------------------------------------------------ */
enum { LANG_EN, LANG_FR, LANG_DE, LANG_JP, LANG_COUNT };
#define TR(en, fr, de, jp) { en, fr, de, jp }
#define LT(t) ((t)[psp_opt_lang()])

static int psp_opt_lang(void) {
#if defined(VERSION_JP) || defined(VERSION_SH)
    return LANG_JP;
#elif defined(VERSION_EU)
    const u16 l = eu_get_language();
    return (l == 1) ? LANG_FR : ((l == 2) ? LANG_DE : LANG_EN);
#else
    return LANG_EN;
#endif
}

static const char *const sTrTitle[PG_COUNT][LANG_COUNT] = {
    TR("OPTIONS", "OPTIONS", "OPTIONEN", "オプション"),
    TR("GRAPHICS", "GRAPHISMES", "GRAFIK", "グラフィック"),
    TR("AUDIO", "AUDIO", "AUDIO", "オーディオ"),
    TR("CONTROLS", "COMMANDES", "STEUERUNG", "コントロール"),
    TR("TV OUTPUT", "SORTIE TV", "TV AUSGABE", "TVシュツリョク"), /* (the V of the US color font comes from sm64coopdx, see bin/segment2.c) */
    TR("MULTIPLAYER", "MULTIJOUEUR", "MEHRSPIELER", "オンライン"),
    TR("RULES", "REGLES", "REGELN", "ルール"),
    TR("GAMEPLAY", "GAMEPLAY", "GAMEPLAY", "ゲームプレイ"), /* (the US HUD font has no J, Q, V, X or Z: no "Extras", see bin/segment2.c) */
    TR("PACKS", "PACKS", "PAKETE", "パック"),
    TR("HUD", "HUD", "HUD", "HUD"),
    TR("HOST", "HOTE", "HOST", "ホスト"), /* (color font letters only) */
    TR("JOIN", "REJOINDRE", "BEITRETEN", "サンカ"),
};
static const char *const sTrLabel[OPT_COUNT][LANG_COUNT] = {
    TR("FPS Limit", "Limite de FPS", "FPS-Limit", "FPSセイゲン"),
    TR("Frame Pacing", "Cadence", "Bildtempo", "フレームペース"),
    TR("FPS Counter", "Compteur FPS", "FPS-Anzeige", "FPSヒョウジ"),
    TR("Show Sound CPU", "Afficher CPU son", "Sound-CPU zeigen", "サウンドCPUヒョウジ"),
    TR("Object Distance", "Distance objets", "Objektdistanz", "オブジェクトキョリ"),
    TR("Far Distance", "Distance lointaine", "Fernsicht", "エンキョリ"),
    TR("Object Culling", "Masquage objets", "Objekt-Culling", "オブジェクトカリング"),
    TR("TV Output", "Sortie TV", "TV-Ausgabe", "TVシュツリョク"),
    TR("TV Aspect", "Format TV", "TV-Format", "TVヒリツ"),
    TR("TV Width", "Largeur TV", "TV-Breite", "TVヨコハバ"),
    TR("TV Height", "Hauteur TV", "TV-Höhe", "TVタカサ"),
    TR("TV Vertical Shift", "Décalage vertical TV", "TV vertikal", "TVタテイチ"),
    TR("Character", "Personnage", "Charakter", "キャラクター"),
    TR("Texture Pack", "Pack de textures", "Texturpaket", "テクスチャパック"),
    TR("Screen Aspect", "Format de l'écran", "Bildformat", "ガメンノ ヒリツ"),
    TR("Invert Horizontal Camera", "Inverser caméra horiz.", "Kamera horizontal umkehren", "カメラ ヨコ ハンテン"),
    TR("Invert Vertical Camera", "Inverser caméra vert.", "Kamera vertikal umkehren", "カメラ タテ ハンテン"),
    TR("Center Camera", "Centrer la caméra", "Kamera zentrieren", "カメラヲ ウシロニ"),
    TR("Smooth C-Camera", "Caméra C fluide", "Sanfte C-Kamera", "Cカメラヲ ナメラカニ"),
    TR("Stick Response", "Réponse du stick", "Stick-Verhalten", "スティックノ ハンノウ"),
    TR("Stay in Level After Star", "Rester après une étoile", "Nach Stern im Level bleiben", "スターノアトモ コースニノコル"),
    TR("Pause Anywhere", "Pause partout", "Überall pausieren", "ドコデモ ポーズ"),
    TR("Skip Intro Cutscene", "Passer l'intro", "Intro überspringen", "オープニングを トバス"),
    TR("Exit Course Anytime", "Quitter le niveau partout", "Level jederzeit verlassen", "イツデモ コースカラ デル"),
    TR("Keep Cap", "Garder la casquette", "Mütze behalten", "ボウシヲ ナクサナイ"),
    TR("No Fall Damage", "Sans dégâts de chute", "Kein Fallschaden", "オチテモ ダメージナシ"),
    TR("Infinite Lives", "Vies infinies", "Unendliche Leben", "ザンキ ムゲン"),
    TR("Enemy Bouncing", "Rebond sur ennemis", "Gegner-Sprung", "テキデ タカク ハネル"),
    TR("Improved Hanging", "Suspension améliorée", "Besseres Hangeln", "ブラサガリヲ カイゼン"),
    TR("Improved Swimming", "Nage améliorée", "Besseres Schwimmen", "オヨギヲ カイゼン"),
    TR("Skip Act Select", "Passer le choix d'épisode", "Episodenwahl überspringen", "エピソードセンタクヲ トバス"),
    TR("Character Movesets", "Mouvements des persos", "Figuren-Bewegungen", "キャラゴトノ ウゴキ"),
    TR("4:3 HUD", "HUD 4:3", "HUD 4:3", "HUD 4:3"),
    TR("Always Show Health", "Toujours voir l'énergie", "Energie immer zeigen", "パワーメーターヲ ツネニヒョウジ"),
    TR("Hide HUD", "Masquer le HUD", "HUD ausblenden", "HUDヲ カクス"),
    TR("Fast Text", "Texte rapide", "Schneller Text", "メッセージヲ ハヤク"),
    TR("Reset to Defaults", "Réinitialiser", "Zurücksetzen", "ショキチニモドス"),
};
static const char *const sTrPacing[2][LANG_COUNT] = {
    TR("Keep FPS", "Garder les FPS", "FPS halten", "FPSユウセン"),
    TR("Keep Speed", "Garder la vitesse", "Tempo halten", "スピードユウセン"),
};
static const char *const sTrOnOff[2][LANG_COUNT] = {
    TR("Off", "Non", "Aus", "オフ"),
    TR("On", "Oui", "Ein", "オン"),
};
static const char *const sTrCull[2][LANG_COUNT] = {
    TR("Original", "Original", "Original", "オリジナル"),
    TR("Vertical", "Vertical", "Vertikal", "スイチョク"),
};
static const char *const sTrStick[2][LANG_COUNT] = {
    TR("Original", "Original", "Original", "オリジナル"),
    TR("Precise", "Précis", "Präzise", "セイミツ"),
};
static const char *const sTrUp[LANG_COUNT] = TR("Up", "Haut", "Hoch", "ウエ");
static const char *const sTrDown[LANG_COUNT] = TR("Down", "Bas", "Runter", "シタ");
static const char *const sTrTvReset[LANG_COUNT] = TR("Reset TV Settings", "Réinit. réglages TV", "TV zurücksetzen", "TVセッテイをショキカ");
static const char *const sTrTvSafe[LANG_COUNT] = TR("Safe mode", "Mode sûr", "Sicherer Modus", "アンゼン");
static const char *const sTrTvNoSupport[LANG_COUNT] = TR("Not supported", "Non compatible", "Nicht unterstützt", "ヒタイオウ");
static const char *const sTrTvHelp[LANG_COUNT] = TR("A: Reconnect TV", "A: Reconnecter la TV", "A: TV neu verbinden", "A: TVサイセツゾク");
static const char *const sTrCable[3][LANG_COUNT] = {
    TR("No cable", "Pas de cable", "Kein Kabel", "No cable"),
    TR("AV cable", "Câble AV", "AV-Kabel", "AV cable"),
    TR("Component cable", "Cable composante", "Komponenten-Kabel", "Component cable"),
};
static const char *const sTrTvKeep[LANG_COUNT] = TR("A: keep %s (%d)", "A: garder %s (%d)", "A: %s behalten (%d)", "A: OK %s (%d)");
static const char *const sTrSndMode[3][LANG_COUNT] = {
    TR("Stereo", "Stéréo", "Stereo", "ステレオ"),
    TR("Mono", "Mono", "Mono", "モノラル"),
    TR("Headset", "Casque", "Kopfhörer", "ヘッドホン"),
};
static const char *const sTrPage[7][LANG_COUNT] = {
    TR("Graphics", "Graphismes", "Grafik", "グラフィック"),
    TR("Audio", "Audio", "Audio", "オーディオ"),
    TR("Controls", "Commandes", "Steuerung", "コントロール"),
    TR("TV Settings", "Réglages TV", "TV-Einstellungen", "TVセッテイ"),
    TR("Gameplay", "Gameplay", "Gameplay", "ゲームプレイ"),
    TR("Texture Packs", "Packs de textures", "Texturpakete", "テクスチャパック"),
    TR("Display", "Affichage", "Anzeige", "ヒョウジ"),
};
static const char *const sTrSec[2][LANG_COUNT] = {
    TR("System Settings", "Réglages système", "Systemeinstellungen", "システムセッテイ"),
    TR("Game Settings", "Réglages du jeu", "Spieleinstellungen", "ゲームセッテイ"),
};
static const char *const sTrPackOff[LANG_COUNT] = TR("Original textures", "Textures d'origine", "Originaltexturen", "オリジナル");
static const char *const sTrInUse[LANG_COUNT] = TR("In use", "Utilisé", "Aktiv", "シヨウチュウ");
static const char *const sTrAudio[3][LANG_COUNT] = {
    TR("Music Volume", "Volume musique", "Musiklautstärke", "オンガクボリューム"),
    TR("Effects Volume", "Volume effets", "Effektlautstärke", "コウカオンボリューム"),
    TR("Sound Mode", "Mode sonore", "Tonmodus", "サウンドモード"),
};
static const char *const sTrDead[LANG_COUNT] = TR("Stick Deadzone", "Zone morte du stick", "Stick-Totzone", "スティックデッドゾーン");
static const char *const sTrBind[NUM_BINDS][LANG_COUNT] = {
    TR("A Button", "Bouton A", "A-Taste", "Aボタン"),
    TR("B Button", "Bouton B", "B-Taste", "Bボタン"),
    TR("Start", "Start", "Start", "スタート"),
    TR("L Trigger", "Gâchette L", "L-Taste", "Lトリガー"),
    TR("R Trigger", "Gâchette R", "R-Taste", "Rトリガー"),
    TR("Z Trigger", "Gâchette Z", "Z-Taste", "Zトリガー"),
    TR("C-Up", "C-Haut", "C-Hoch", "Cウエ"),
    TR("C-Down", "C-Bas", "C-Runter", "Cシタ"),
    TR("C-Left", "C-Gauche", "C-Links", "Cヒダリ"),
    TR("C-Right", "C-Droite", "C-Rechts", "Cミギ"),
};
/* physical PSP buttons, in the same order as sPhys[] */
static const char *const sTrPhys[12][LANG_COUNT] = {
    TR("Cross", "Croix", "Kreuz", "バツ"),
    TR("Circle", "Rond", "Kreis", "マル"),
    TR("Square", "Carré", "Quadrat", "シカク"),
    TR("Triangle", "Triangle", "Dreieck", "サンカク"),
    TR("L Trig", "L", "L", "L"),
    TR("R Trig", "R", "R", "R"),
    TR("Select", "Select", "Select", "セレクト"),
    TR("Start", "Start", "Start", "スタート"),
    TR("D-Up", "Haut", "Hoch", "ウエ"),
    TR("D-Down", "Bas", "Runter", "シタ"),
    TR("D-Left", "Gauche", "Links", "ヒダリ"),
    TR("D-Right", "Droite", "Rechts", "ミギ"),
};
static const char *const sTrNone[LANG_COUNT] = TR("None", "Aucun", "Keine", "ナシ");
#define GA "\x01" /* the game's A button icon (psp_opt_str draws them; "GB" ": ..." keeps the escape apart from the next letters) */
#define GB "\x02" /* B button icon */
#define GR "\x03" /* R button icon */
static const char *const sTrPress[LANG_COUNT] = TR("Press a button", "Appuyez sur un bouton", "Taste drücken", "ボタンをおして");
static const char *const sTrBack[LANG_COUNT] = TR(GB ": Return", GB ": Retour", GB ": Zurück", GB ": モドル");
static const char *const sTrChange[LANG_COUNT] = TR("A: Change", "A: Changer", "A: Ändern", "A: ヘンコウ");
static const char *const sTrWait[LANG_COUNT] = TR("Wait to cancel", "Patientez pour annuler", "Warten zum Abbrechen", "ホウチデキャンセル");
static const char *const sTrOptions[LANG_COUNT] = TR("Options", "Options", "Optionen", "オプション");

#if PSP_NETPLAY
/* The host settings (sm64coopdx's "Host Settings"): the rules of the rooms this console hosts. They are chosen on the file select (Options -> Multiplayer ->
 * Host a Game) before the room opens and travel to the client with the welcome (pc/psp_netplay.c), so both consoles play by the host's; they are not in
 * the pause menu: a room keeps its rules from start to end. Stored in sm64config.txt, [Multiplayer]. */
static int sHs[PSP_NP_SET_COUNT] = { 1, 2, 1, 0, 1, 0, 0, 0 }; /* (PSP_NP_SET_DEFAULTS) */
static const int sHsCount[PSP_NP_SET_COUNT] = { 2, 3, 3, 3, 2, 2, 2, 2 };
static const char *const sHsKey[PSP_NP_SET_COUNT] = { "nametags", "player_interaction", "knockback_strength", "on_star_collection", "bubble_on_death",
                                                       "skip_intro", "pause_anywhere", "character_movesets" };
static const char *const sHsCfg[PSP_NP_SET_COUNT][3] = {
    { "Off", "On", NULL }, { "Non-solid", "Solid", "Friendly Fire" }, { "Weak", "Normal", "Too much" }, { "Leave Level", "Stay in Level", "Non-Stop" },
    { "Off", "On", NULL }, { "Off", "On", NULL }, { "Off", "On", NULL }, { "Off", "On", NULL },
};
/* sm64coopdx's own wording (its lang files, HOST_SETTINGS) where it fits the font */
static const char *const sTrHsLabel[PSP_NP_SET_COUNT][LANG_COUNT] = {
    TR("Nametags", "Afficher Pseudos", "Nametags", "ネームタグ"),
    TR("Player Interaction", "Interactions joueurs", "Spielerinteraktion", "プレイヤーノ セッショク"),
    TR("Knockback Strength", "Puissance du recul", "Rückstoßstärke", "フットビ"),
    TR("On Star Collection", "Obtention d'étoile", "Beim Stern sammeln", "スターを トッタラ"),
    TR("Bubble On Death", "Bulles (mort)", "Blase beim Tod", "ヤラレタラ バブル"),
    TR("Skip Intro Cutscene", "Passer l'intro", "Intro überspringen", "オープニングを トバス"),
    TR("Pause Anywhere", "Pause partout", "Überall pausieren", "ドコデモ ポーズ"),
    TR("Character Movesets", "Mouvements des persos", "Figuren-Bewegungen", "キャラゴトノ ウゴキ"),
};
static const char *const sTrHsVal[PSP_NP_SET_COUNT][3][LANG_COUNT] = {
    { TR("Off", "Non", "Aus", "オフ"), TR("On", "Oui", "Ein", "オン"), TR("", "", "", "") },
    { TR("Non-solid", "Intangible", "Durchlässig", "スリヌケ"), TR("Solid", "Solide", "Fest", "ブツカル"),
      TR("Friendly Fire", "Dégâts alliés", "Eigenbeschuss", "ダメージアリ") },
    { TR("Weak", "Faible", "Schwach", "ヨワイ"), TR("Normal", "Normal", "Normal", "フツウ"), TR("Too much", "Beaucoup trop", "Zu stark", "ツヨスギ") },
    { TR("Leave Level", "Sortir du niveau", "Level verlassen", "コースを デル"), TR("Stay in Level", "Rester dans le niveau", "Im Level bleiben", "コースニ ノコル"),
      TR("Non-Stop", "Non-stop", "Non-Stop", "ノンストップ") },
    { TR("Off", "Non", "Aus", "オフ"), TR("On", "Oui", "Ein", "オン"), TR("", "", "", "") },
    { TR("Off", "Non", "Aus", "オフ"), TR("On", "Oui", "Ein", "オン"), TR("", "", "", "") },
    { TR("Off", "Non", "Aus", "オフ"), TR("On", "Oui", "Ein", "オン"), TR("", "", "", "") },
    { TR("Off", "Non", "Aus", "オフ"), TR("On", "Oui", "Ein", "オン"), TR("", "", "", "") },
};

unsigned int psp_options_np_host_settings(void) {
    unsigned int set = 0;
    int i;
    for (i = 0; i < PSP_NP_SET_COUNT; i++) {
        set |= (unsigned int) (sHs[i] & 15) << (4 * i);
    }
    return set;
}
#endif

#if PSP_NETPLAY
static const char *const sTrRules[1][LANG_COUNT] = {
    TR("Room Rules", "Règles de la partie", "Raumregeln", "ヘヤノ ルール"),
};
#endif
static const char *const sTrNet[4][LANG_COUNT] = {
    TR("Multiplayer", "Multijoueur", "Mehrspieler", "オンライン"),
    TR("Host a Game", "Créer une partie", "Spiel hosten", "ホストニナル"),
    TR("Join a Game", "Rejoindre", "Spiel beitreten", "サンカスル"),
    TR("Leave Room", "Quitter la partie", "Raum verlassen", "ヘヤを デル"),
};
static const char *const sTrExit[2][LANG_COUNT] = {
    TR("Exit to Title", "Retour au titre", "Zum Titelbild", "タイトルニ モドル"),
    TR("Press " GA " again to exit", "Appuie encore sur " GA, "Nochmal " GA " zum Beenden", "モウイチド " GA "デ モドル"),
};
/* The file select's texts: its SELECT hint and line, and the Multiplayer pages' rooms */
static const char *const sTrFs[16][LANG_COUNT] = {
    TR("SELECT: Options", "SELECT : Options", "SELECT: Optionen", "セレクト: オプション"),
    TR("Host: pick a file to open the room", "Hôte : choisis un fichier", "Host: Datei wählen", "ホスト: ファイルを エラブ"),
    TR("Cancel Hosting", "Annuler", "Hosten abbrechen", "ホストを ヤメル"),
    TR("Reading...", "Lecture...", "Wird gelesen...", "ヨミコミチュウ"),
    TR("Full", "Complet", "Voll", "マンイン"),
    TR("Other version", "Autre version", "Andere Version", "チガウ バージョン"),
    TR("No answer", "Pas de réponse", "Keine Antwort", "ヘンジナシ"),
    TR("No rooms found", "Aucune partie", "Keine Spiele", "ヘヤガ ミツカリマセン"),
    TR("Search Again", "Chercher encore", "Neu suchen", "サガシナオス"),
    TR("Room", "Partie", "Raum", "ヘヤ"),
    TR("Looking for rooms...", "Recherche...", "Suche...", "サガシテイマス"),
    TR("In a room", "Dans une partie", "Im Raum", "ヘヤニ イマス"),
    TR("%d/%d", "%d/%d", "%d/%d", "%d/%d"), /* players (the US / European fonts got their slash in bin/segment2.c) */
    TR("Open Room", "Ouvrir la partie", "Raum öffnen", "ヘヤを ツクル"),
    TR("Change these on the file select (SELECT)", "Se change à l'écran des fichiers (SELECT)", "Im Dateimenü ändern (SELECT)",
       "ファイルセンタクデ ヘンコウ (セレクト)"),
    TR("Turn the WLAN switch on", "Active l'interrupteur WLAN", "WLAN-Schalter einschalten", "WLANスイッチヲ オンニ"),
};
static const char *const sFsRegion[4][2] = { { "U", "US" }, { "J", "JP" }, { "E", "EU" }, { "S", "SH" } };

static int psp_fs_in_room(void) {
    const int st = psp_netplay_state();
    return st == PSP_NP_HOSTING || st == PSP_NP_JOINING || st == PSP_NP_CONNECTED;
}

/* a room of the list: its host's nickname, then its character, players and version (or why it cannot be joined) */
static void psp_fs_room_lines(const PspNpRoom *r, char *l1, int n1, char *l2, int n2) {
    const char *reg = "?";
    int k;
    for (k = 0; k < 4; k++) {
        if (r->region == sFsRegion[k][0][0]) {
            reg = sFsRegion[k][1];
        }
    }
    snprintf(l1, (size_t) n1, "%s", r->name[0] ? r->name : LT(sTrFs[9]));
    switch (r->status) {
        case PSP_NP_ROOM_READING: snprintf(l2, (size_t) n2, "%s", LT(sTrFs[3])); break;
        case PSP_NP_ROOM_SILENT: snprintf(l2, (size_t) n2, "%s", LT(sTrFs[6])); break;
        case PSP_NP_ROOM_OTHER: snprintf(l2, (size_t) n2, "%s", LT(sTrFs[5])); break;
        default: {
            char pl[24];
            snprintf(pl, sizeof(pl), LT(sTrFs[12]), r->players, r->maxPlayers);
            snprintf(l2, (size_t) n2, "%s - %s - %s%s%s", (r->character < PSP_CHAR_COUNT) ? sCharTxt[r->character] : "?", pl, reg,
                     (r->status == PSP_NP_ROOM_FULL) ? " - " : "", (r->status == PSP_NP_ROOM_FULL) ? LT(sTrFs[4]) : "");
            break;
        }
    }
}
#define IS_ROOM_ROW(row) ((row) >= ROW_ROOM0 && (row) < ROW_ROOM0 + PSP_NP_MAX_ROOMS)
#define IS_RULE_ROW(row) ((row) >= ROW_RULE0 && (row) < ROW_RULE0 + PSP_NP_SET_COUNT)

static const char *psp_opt_label(int row) {
    if (row == ROW_EXITTITLE) return LT(sTrExit[sExitConfirm > 0 ? 1 : 0]);
    if (row == ROW_NETPAGE) return LT(sTrNet[0]);
    if (row == ROW_NETHOST) {
        /* (file select: the same row leaves a room or cancels a room about to open) */
        if (sFsMode && psp_fs_in_room()) return LT(sTrNet[3]);
        return (sFsMode && sFsHostPending) ? LT(sTrFs[2]) : LT(sTrNet[1]);
    }
    if (row == ROW_HOSTOPEN) return LT(sTrFs[13]);
    if (row == ROW_ROOMSEARCH) return LT(sTrFs[8]);
    if (IS_ROOM_ROW(row)) {
        static char nm[40], st[64];
        psp_fs_room_lines(&sFsRooms[row - ROW_ROOM0], nm, (int) sizeof(nm), st, (int) sizeof(st));
        return nm;
    }
    if (row == ROW_NETJOIN) return LT(sTrNet[2]);
    if (row == ROW_NETLEAVE) return LT(sTrNet[3]);
#if PSP_NETPLAY
    if (row == ROW_NETRULES) return LT(sTrRules[0]);
    if (row >= ROW_RULE0 && row < ROW_RULE0 + PSP_NP_SET_COUNT) return LT(sTrHsLabel[row - ROW_RULE0]);
#endif
    if (row < OPT_COUNT) return LT(sTrLabel[row]);
    if (row == ROW_VIDEO) return LT(sTrPage[0]);
    if (row == ROW_AUDIO) return LT(sTrPage[1]);
    if (row == ROW_MUSIC) return LT(sTrAudio[0]);
    if (row == ROW_SFX) return LT(sTrAudio[1]);
    if (row == ROW_SOUNDMODE) return LT(sTrAudio[2]);
    if (row == ROW_AUDRESET) return LT(sTrLabel[OPT_RESET]);
    if (row == ROW_CONTROLS) return LT(sTrPage[2]);
    if (row == ROW_TVPAGE) return LT(sTrPage[3]);
    if (row == ROW_GAMEPLAY) return LT(sTrPage[4]);
    if (row == ROW_GPRESET) return LT(sTrLabel[OPT_RESET]);
    if (row == ROW_PACKS) return LT(sTrPage[5]);
    if (row == ROW_DISPLAY) return LT(sTrPage[6]);
    if (row == ROW_DISPRESET) return LT(sTrLabel[OPT_RESET]);
    if (row == ROW_SECSYS) return LT(sTrSec[0]);
    if (row == ROW_SECGAME) return LT(sTrSec[1]);
    if (IS_PACK_ROW(row)) {
        const char *name = (row == ROW_PACK0) ? LT(sTrPackOff) : psp_opt_texpacks()[row - ROW_PACK0];
        if (row - ROW_PACK0 == sVal[OPT_TEXPACK]) {
            static char inUse[96]; /* (the pack in use says so after its name) */
            snprintf(inUse, sizeof(inUse), "%s (%s)", name, LT(sTrInUse));
            return inUse;
        }
        return name;
    }
    if (row == ROW_TVRESET) return LT(sTrTvReset);
    if (row == ROW_DEAD) return LT(sTrDead);
    if (row == ROW_CTRLRESET) return LT(sTrLabel[OPT_RESET]);
    return LT(sTrBind[row - ROW_BIND0]);
}

/* single-line rows (page entries and "Reset"): the text is centered in the box, with no value line */
static int psp_opt_is_action(int row) {
    return row == OPT_RESET || row == ROW_VIDEO || row == ROW_AUDIO || row == ROW_CONTROLS || row == ROW_TVPAGE || row == ROW_TVRESET || row == ROW_CTRLRESET || row == ROW_AUDRESET
        || row == ROW_NETPAGE || row == ROW_NETHOST || row == ROW_NETJOIN || row == ROW_NETLEAVE || row == ROW_NETRULES || row == ROW_EXITTITLE
        || row == ROW_GAMEPLAY || row == ROW_GPRESET || row == ROW_PACKS || IS_PACK_ROW(row) || row == ROW_DISPLAY || row == ROW_DISPRESET
        || row == ROW_SECSYS || row == ROW_SECGAME || row == ROW_HOSTOPEN || row == ROW_ROOMSEARCH;
}

/* can the "TV Output" row be used? (module loaded + slim PSP; the cable is not required). Queried now and then, not every frame. */
static int sNcPoll = 0;  /* countdown to the next cable query (0 on opening: queried on the first frame) */
static int sNoCable = 0; /* cable not detected (queried every ~0.25 s while drawing the menu): the TV row is shown grey and does not go up */
static int psp_opt_tv_ready(void) {
    static int sPoll = 0, sReady = 0;
    if (--sPoll <= 0) {
        sPoll = 20;
        sReady = psp_dve_tv_ready();
    }
    return sReady;
}

/* can the TV page be entered? It needs the TV module and the video cable plugged in (cable_state: 0 = none; -1 = unknown, let through), whatever value TV Output
 * has: without a cable the game already returned the image to the console screen (the setting is kept and the TV turns on by itself when the cable is connected). */
static int psp_opt_tv_access_now(void) {
    return psp_dve_tv_ready() && psp_dve_cable_state() != 0;
}

/* Without a video cable (or without TV support) the whole TV page is grey and nothing on it changes, TV Output included: the saved values are kept and the
 * TV turns on by itself with them when the cable is plugged in (gfx_scegu.c, cable watcher). An unknown cable state (no cable module) does not lock it. */
static int psp_opt_tv_locked(void) {
    return !psp_opt_tv_ready() || sNoCable;
}

/* With TV Output at Off nothing else on the TV page works (format, width, height and reset): there is no TV image to adjust. They are shown grey and do not change. */
static int psp_opt_tv_row_off(int row) {
    return (row == OPT_TVASPECT || row == OPT_TVAREA || row == OPT_TVAREAY || row == OPT_TVSHIFT || row == ROW_TVRESET)
           && (sVal[OPT_TVOUT] == 0 || psp_opt_tv_locked());
}
static int sTvAcc; /* copy updated every ~0.25 s while drawing the menu */

static const char *psp_opt_value_text(int row) {
    static char buf[64];
    switch (row) {
        case OPT_FPSCAP: return psp_netplay_state() == PSP_NP_CONNECTED ? sFpsTxt[psp_opt_fps_cap() >= 60] : sFpsTxt[sVal[row]];
        case OPT_NETCHAR: return sCharTxt[sVal[row]];
#if PSP_NETPLAY
        case ROW_RULE0: case ROW_RULE0 + 1: case ROW_RULE0 + 2: case ROW_RULE0 + 3: case ROW_RULE0 + 4: case ROW_RULE0 + 5: case ROW_RULE0 + 6: case ROW_RULE0 + 7: {
            const int k = row - ROW_RULE0;
            const int v = (sPage == PG_HOST) ? sHs[k] : psp_np_room_setting(k); /* (Host a Game: the rules being picked; elsewhere the room's) */
            return LT(sTrHsVal[k][(v >= 0 && v < sHsCount[k]) ? v : 0]);
        }
#endif
        case OPT_PACING: return LT(sTrPacing[sVal[row]]);
        case OPT_SHOWFPS: return LT(sTrOnOff[sVal[row]]);
        case OPT_SOUNDCPU: return LT(sTrOnOff[sVal[row]]);
        case OPT_OBJDIST: return sObjTxt[sVal[row]];
        case OPT_FARDIST: return sFarTxt[sVal[row]];
        case OPT_CULLOBJ: return LT(sTrCull[sVal[row]]);
        case OPT_CAMINVX: case OPT_CAMINVY: case OPT_CAMCENTER: case OPT_CAMSMOOTH: return LT(sTrOnOff[sVal[row]]);
        case OPT_STICKRESP: return LT(sTrStick[sVal[row]]);
        case OPT_TEXPACK: return sVal[row] == 0 ? LT(sTrOnOff[0]) : psp_opt_texpacks()[sVal[row]];
        case OPT_GP_STAR: case OPT_GP_PAUSE: case OPT_GP_INTRO: case OPT_GP_EXIT: case OPT_GP_CAP: case OPT_GP_NOFALL: case OPT_GP_LIVES:
        case OPT_GP_BOUNCE: case OPT_GP_HANG: case OPT_GP_SWIM: case OPT_GP_SKIPACT: case OPT_GP_MOVESET:
        case OPT_GP_HUD43: case OPT_GP_HPBAR: case OPT_GP_NOHUD: case OPT_GP_FASTTEXT:
#if PSP_NETPLAY
            if (!OPT_IS_HUDOPT(row) && psp_opt_room_rules()) {
                /* grey row: show what is in force in the room, not the choice kept for later */
                int k, v;
                switch (row) {
                    case OPT_GP_STAR: k = PSP_NP_SET_STAR; break;
                    case OPT_GP_PAUSE: k = PSP_NP_SET_PAUSEANY; break;
                    case OPT_GP_INTRO: k = PSP_NP_SET_SKIPINTRO; break;
                    case OPT_GP_MOVESET: k = PSP_NP_SET_MOVESETS; break;
                    case OPT_GP_EXIT: return LT(sTrOnOff[psp_netplay_state() == PSP_NP_CONNECTED]); /* (with someone in the room the course can always be left) */
                    default: return LT(sTrOnOff[0]);
                }
                v = psp_np_room_setting(k);
                return LT(sTrHsVal[k][(v >= 0 && v < sHsCount[k]) ? v : 0]);
            }
#endif
            return LT(sTrOnOff[sVal[row]]);
        case OPT_TVASPECT: return sTvAspTxt[sVal[row]];
        case OPT_SCREEN43: return sScrAspTxt[sVal[row]];
        case OPT_TVAREA:
        case OPT_TVAREAY: return sTvAreaTxt[sVal[row]];
        case OPT_TVSHIFT: {
            const int sh = sVal[row] - TV_SHIFT_MAX;
            if (sh == 0) {
                snprintf(buf, sizeof(buf), "0");
            } else {
                snprintf(buf, sizeof(buf), "%s %d", LT(sh > 0 ? sTrDown : sTrUp), sh > 0 ? sh : -sh);
            }
            return buf;
        }
        case OPT_TVOUT:
            if (!psp_opt_tv_ready()) {
                /* cause + code (to know why it is not available: module not loaded, PSP-1000 or safe mode) */
                int det;
                switch (psp_dve_status(&det)) {
                    case PSP_DVE_LOAD_FAILED: snprintf(buf, sizeof(buf), "Plugin error %08X", (unsigned int) det); break;
                    case PSP_DVE_PSP1000: /* a model without the TV output this game supports (PSP-1000, PSP Go, PSP Street...): see psp_dve_probe */
                        snprintf(buf, sizeof(buf), "%s", LT(sTrTvNoSupport));
                        break;
                    default: snprintf(buf, sizeof(buf), "%s", LT(sTrTvSafe)); break;
                }
                return buf;
            }
            return (sVal[row] == 0) ? LT(sTrOnOff[0]) : sTvTxt[sVal[row]];
        case ROW_DEAD:
            snprintf(buf, sizeof(buf), "%u", configDeadzone);
            return buf;
        case ROW_MUSIC:
            snprintf(buf, sizeof(buf), "%d%%", sMusic);
            return buf;
        case ROW_SFX:
            snprintf(buf, sizeof(buf), "%d%%", sSfx);
            return buf;
        case ROW_SOUNDMODE: return LT(sTrSndMode[sSndMode]);
        default:
            if (IS_ROOM_ROW(row)) {
                char nm[40];
                psp_fs_room_lines(&sFsRooms[row - ROW_ROOM0], nm, (int) sizeof(nm), buf, (int) sizeof(buf));
                return buf;
            }
            if (row >= ROW_BIND0 && row < ROW_BIND0 + NUM_BINDS) {
                if (sCapture == row - ROW_BIND0) {
                    return LT(sTrPress);
                }
                psp_opt_mask_disp(*sBind[row - ROW_BIND0].mask, buf, sizeof(buf));
                return buf;
            }
            return "";
    }
}

/* are there more values to the left / right? (for the arrows) */
/* Greyed-out row (not usable now): shown grey and the cursor skips it. */
/* Exception: only the "TV Settings" row (in Graphics) can be selected even if it is greyed out, so that the reason (no cable, etc.) can be read below; pressing X plays the buzz. */
/* Multiplayer rows: Host / Join only when nothing is running (or after an error); Leave only when something is. */
/* The fps limit in force: while a multiplayer link is up the game is held at 30 fps (at 60 fps the PSP can't keep up with the game plus the WLAN link).
 * The chosen FPS Limit is kept and comes back when the link ends. */
/* The pacing in force: online it is always "Keep Speed". With "Keep FPS", a scene that does not fit at 60 makes the game run slower
 * than real time; online that console then sends fewer ticks per second, the other player looks slowed down and the delay grows. */
int psp_opt_keep_speed(void) {
    return gPspOptKeepSpeed || psp_netplay_state() == PSP_NP_CONNECTED;
}
int psp_opt_fps_cap(void) {
    if (psp_netplay_state() != PSP_NP_CONNECTED) {
        return gPspOptFpsCap;
    }
    return 30;
}
static int psp_opt_net_grey(int row) {
    const int st = psp_netplay_state();
    if (row == ROW_NETHOST || row == ROW_NETJOIN) return st != PSP_NP_OFF && st != PSP_NP_ERROR;
    if (row == ROW_NETLEAVE) return st == PSP_NP_OFF;
    return 0;
}
static int psp_opt_row_grey(int row) {
    if (row == ROW_EXITTITLE) return psp_netplay_in_room(); /* (in a room, Leave Room first: the Multiplayer page) */
#if PSP_NETPLAY
    /* the room's rules: shown, not changed (a sm64coopdx client sees them greyed out too); only Host a Game changes them, before the room opens */
    if (IS_RULE_ROW(row)) return sPage != PG_HOST;
#endif
    if (row == ROW_NETPAGE) return sFsMode && !sFsWlan; /* (file select: the WLAN switch is off, or there is no WLAN) */
    if (IS_ROOM_ROW(row)) return row - ROW_ROOM0 >= sFsRoomCount || sFsRooms[row - ROW_ROOM0].status != PSP_NP_ROOM_OPEN;
    if (sFsMode && row == ROW_NETHOST) return 0;
    if (sFsMode && row == ROW_NETJOIN) return psp_fs_in_room();
    if (row == ROW_NETHOST || row == ROW_NETJOIN || row == ROW_NETLEAVE) return psp_opt_net_grey(row);
    if (row == OPT_FPSCAP && psp_netplay_state() == PSP_NP_CONNECTED) return 1; /* held at 30 while online */
    /* Gameplay: changed only on the file select, before a game starts (in the pause it is shown as it is); in a room its rules decide (the choice is
     * kept for later) */
    if (OPT_IS_GP(row) && !OPT_IS_HUDOPT(row) && (psp_opt_room_rules() || !sFsMode)) return 1;
    if (row == ROW_GPRESET) return psp_opt_room_rules() || !sFsMode;
    return (row == OPT_TVOUT && psp_opt_tv_locked()) || (row == ROW_TVPAGE && !sTvAcc) || psp_opt_tv_row_off(row);
}

/* The other player's character can't be picked (no two players are the same character): the Character row skips it */
static int sNpLinked;
static int sNpPeerKnown;
static int sNpPeerChar; /* the other player's character (PSP_CHAR_*) */
static int psp_opt_char_taken(int c) {
    return sNpLinked && sNpPeerKnown && c == sNpPeerChar;
}
/* the next character from cur in that direction that is free (-1: none) */
static int psp_opt_char_next(int cur, int dir) {
    int v;
    for (v = cur + dir; v >= 0 && v < PSP_CHAR_COUNT; v += dir) {
        if (!psp_opt_char_taken(v)) {
            return v;
        }
    }
    return -1;
}

static int psp_opt_can_dec(int row) {
#if PSP_NETPLAY
    if (IS_RULE_ROW(row)) return sPage == PG_HOST && sHs[row - ROW_RULE0] > 0;
#endif
    if ((OPT_IS_GP(row) && psp_opt_row_grey(row)) || psp_opt_tv_row_off(row) || (row == OPT_FPSCAP && psp_netplay_state() == PSP_NP_CONNECTED)) return 0;
    if (row == ROW_DEAD) return configDeadzone > 0;
    if (row == ROW_MUSIC) return sMusic > 0;
    if (row == ROW_SFX) return sSfx > 0;
    if (row == ROW_SOUNDMODE) return sSndMode > 0;
    if (row == OPT_TVOUT) return !psp_opt_tv_locked() && sVal[row] > 0;
    if (row == OPT_NETCHAR) return psp_opt_char_next(sVal[row], -1) >= 0;
    return row < OPT_RESET && sVal[row] > 0;
}
static int psp_opt_can_inc(int row) {
#if PSP_NETPLAY
    if (IS_RULE_ROW(row)) return sPage == PG_HOST && sHs[row - ROW_RULE0] < sHsCount[row - ROW_RULE0] - 1;
#endif
    if ((OPT_IS_GP(row) && psp_opt_row_grey(row)) || psp_opt_tv_row_off(row) || (row == OPT_FPSCAP && psp_netplay_state() == PSP_NP_CONNECTED)) return 0;
    if (row == ROW_DEAD) return configDeadzone < DEAD_MAX;
    if (row == ROW_MUSIC) return sMusic < 100;
    if (row == ROW_SFX) return sSfx < 100;
    if (row == ROW_SOUNDMODE) return sSndMode < 2;
    if (row == OPT_TVOUT) return !psp_opt_tv_locked() && psp_dve_cable_state() != 0 && sVal[row] < ((psp_dve_cable() == PSP_CABLE_COMPONENT) ? 3 : 2);
    if (row == OPT_NETCHAR) return psp_opt_char_next(sVal[row], 1) >= 0;
    return row < OPT_RESET && sVal[row] < sCount[row] - 1;
}

/* No wrap-around: on the first/last value nothing happens (the arrows at the sides show which way you can go).
 * wrap = 1 only for the A button on two-value rows (Yes/No), where "next" means toggle. */
static void psp_opt_change(int row, int dir, int wrap) {
    int nv;
#if PSP_NETPLAY
    if (IS_RULE_ROW(row)) {
        const int k = row - ROW_RULE0;
        if (sPage != PG_HOST) {
            return;
        }
        nv = sHs[k] + dir;
        if (nv < 0 || nv >= sHsCount[k]) {
            if (!wrap) {
                return;
            }
            nv = (nv + sHsCount[k]) % sHsCount[k]; /* (X goes round; the arrows stop at the ends) */
        }
        sHs[k] = nv;
        sFsHsDirty = 1;
        play_sound(SOUND_MENU_CHANGE_SELECT, gDefaultSoundArgs);
        return;
    }
#endif
    if (psp_opt_tv_row_off(row) || (row == OPT_FPSCAP && psp_netplay_state() == PSP_NP_CONNECTED)) {
        return; /* (held at 30 fps while online) */
    }
    if (row == ROW_DEAD) {
        nv = (int) configDeadzone + dir * 2;
        if (nv < 0 || nv > DEAD_MAX) {
            return;
        }
        configDeadzone = (unsigned int) nv;
        play_sound(SOUND_MENU_CHANGE_SELECT, gDefaultSoundArgs);
        return;
    }
    if (row == ROW_SOUNDMODE) {
        nv = sSndMode + dir;
        if (nv < 0 || nv > 2) {
            return;
        }
        psp_opt_set_sound_mode(nv);
        play_sound(SOUND_MENU_CHANGE_SELECT, gDefaultSoundArgs);
        return;
    }
    if (row == ROW_MUSIC || row == ROW_SFX) {
        int *vol = (row == ROW_MUSIC) ? &sMusic : &sSfx;
        nv = *vol + dir * VOL_STEP;
        nv = (nv < 0) ? 0 : ((nv > 100) ? 100 : nv);
        if (nv == *vol) {
            return;
        }
        *vol = nv;
        psp_opt_apply();
        play_sound(SOUND_MENU_CHANGE_SELECT, gDefaultSoundArgs); /* it is an effect: it is heard at the new volume */
        return;
    }
    if (row == OPT_TVOUT) {
        /* without module / PSP-1000 / safe mode the row is greyed out: the "cannot move any further" buzz plays */
        const int maxv = (psp_dve_cable() == PSP_CABLE_COMPONENT) ? 3 : 2; /* 480p only with a component cable; 480i and 240p also with the composite one */
        if (psp_opt_tv_locked()) {
            play_sound(SOUND_MENU_CAMERA_BUZZ, gDefaultSoundArgs); /* no TV support, or no cable: the value is kept as it is */
            return;
        }
        nv = sVal[row] + dir;
        if (nv > sVal[row] && nv <= maxv && psp_dve_cable_state() == 0) {
            play_sound(SOUND_MENU_CAMERA_BUZZ, gDefaultSoundArgs); /* cable required: without a detected cable you cannot switch to a TV mode (going down to Off is always possible) */
            return;
        }
        if (nv < 0 || nv > maxv) {
            if (!wrap) {
                if (sTimeX == 0) {
                    play_sound(SOUND_MENU_CAMERA_BUZZ, gDefaultSoundArgs); /* the first / last value (or 480p without a component cable) */
                }
                return;
            }
            nv = 0; /* A button: back to the start */
        }
        sVal[row] = nv;
        gPspOptChanges++;
        psp_opt_apply();
        gfx_scegu_tv_request(nv); /* applied within a few frames, without restarting the game (only 480p stays "on trial": see psp_options_pause_frame) */
        play_sound(SOUND_MENU_CHANGE_SELECT, gDefaultSoundArgs);
        return;
    }
    if (row < 0 || row >= OPT_RESET) {
        return;
    }
    nv = (row == OPT_NETCHAR) ? psp_opt_char_next(sVal[row], dir) : sVal[row] + dir; /* (the other player's character is skipped) */
    if (nv < 0 || nv >= sCount[row]) {
        if (!(wrap && sCount[row] == 2)) {
            return;
        }
        nv = (nv + sCount[row]) % sCount[row];
    }
    sVal[row] = nv;
    gPspOptChanges++;
    psp_opt_apply();
    if (row == OPT_TVASPECT) {
        gfx_scegu_tv_refresh(); /* with the TV on, the buffers are rebuilt with the new format */
    } else if (row == OPT_TVAREA || row == OPT_TVAREAY || row == OPT_TVSHIFT) {
        gfx_scegu_tv_area_refresh(); /* only the image rectangle changes: fast, it can be adjusted by holding the D-pad */
    }
    play_sound(SOUND_MENU_CHANGE_SELECT, gDefaultSoundArgs);
}

/* Graphics "Reset to Defaults": does NOT touch anything TV-related (those settings have their own reset on the TV page). */
static int psp_opt_is_tv_row(int row) {
    return row == OPT_TVOUT || row == OPT_TVASPECT || row == OPT_TVAREA || row == OPT_TVAREAY || row == OPT_TVSHIFT;
}

static void psp_opt_reset(void) {
    int i;
    for (i = 0; i < OPT_RESET; i++) {
        if (!psp_opt_is_tv_row(i) && i != OPT_NETCHAR && i != OPT_TEXPACK && i != OPT_SOUNDCPU && i != OPT_SHOWFPS && !OPT_IS_GP(i)
            && i != OPT_CAMINVX && i != OPT_CAMINVY && i != OPT_CAMCENTER && i != OPT_CAMSMOOTH && i != OPT_STICKRESP) {
            /* (the character, the texture pack, Show Sound CPU, the FPS counter, the camera rows and the Gameplay page are on other pages, with their own resets) */
            sVal[i] = sDef[i];
        }
    }
    gPspOptChanges++;
    psp_opt_apply();
}

/* "Reset TV Settings": TV Aspect, TV Width and TV Height go back to their default. TV Output is left as is (it is whether the TV is on, not an image setting). */
static void psp_opt_reset_tv(void) {
    sVal[OPT_TVASPECT] = sDef[OPT_TVASPECT];
    sVal[OPT_TVAREA] = sDef[OPT_TVAREA];
    sVal[OPT_TVAREAY] = sDef[OPT_TVAREAY];
    sVal[OPT_TVSHIFT] = sDef[OPT_TVSHIFT];
    gPspOptChanges++;
    psp_opt_apply();
    gfx_scegu_tv_refresh(); /* with the TV on, the buffers are rebuilt with the default format and area */
}

static void psp_opt_reset_gameplay(void) {
    int i;
    for (i = OPT_GP_STAR; i < OPT_GP_HUD43; i++) { /* (the HUD rows are on the HUD page: its own reset) */
        sVal[i] = sDef[i];
    }
    gPspOptChanges++;
    psp_opt_apply();
}

/* Display "Reset to Defaults": the 4:3 HUD and the FPS counter (the TV has its own reset, on its page) */
static void psp_opt_reset_display(void) {
    int i;
    for (i = OPT_GP_HUD43; i <= OPT_GP_FASTTEXT; i++) {
        sVal[i] = sDef[i];
    }
    sVal[OPT_SHOWFPS] = sDef[OPT_SHOWFPS];
    gPspOptChanges++;
    psp_opt_apply();
}

static void psp_opt_reset_controls(void) {
    int i;
    for (i = 0; i < NUM_BINDS; i++) {
        *sBind[i].mask = sBind[i].def;
    }
    configDeadzone = DEAD_DEF;
    sVal[OPT_CAMINVX] = sDef[OPT_CAMINVX];
    sVal[OPT_CAMINVY] = sDef[OPT_CAMINVY];
    sVal[OPT_CAMCENTER] = sDef[OPT_CAMCENTER];
    sVal[OPT_CAMSMOOTH] = sDef[OPT_CAMSMOOTH];
    sVal[OPT_STICKRESP] = sDef[OPT_STICKRESP];
    psp_opt_apply();
}

static void psp_opt_reset_audio(void) {
    sMusic = 100;
    sSfx = 100;
    sVal[OPT_SOUNDCPU] = sDef[OPT_SOUNDCPU];
    psp_opt_set_sound_mode(0);
    psp_opt_apply();
}

/* Assigns physical button b to N64 button i. If another action was already using it they are swapped (that one receives what i had), so no action
 * is left without a button and no two actions share a button. */
static void psp_opt_bind(int i, unsigned int b) {
    const unsigned int old = *sBind[i].mask;
    int j;
    for (j = 0; j < NUM_BINDS; j++) {
        if (j != i && (*sBind[j].mask & b)) {
            unsigned int nm = *sBind[j].mask & ~b;
            if (nm == 0) {
                nm = old & ~b;
            }
            if (nm != 0) {
                *sBind[j].mask = nm;
            }
        }
    }
    *sBind[i].mask = b;
}

/* ------------------------------------------------------------------------------------------------------------------------------------------
 * Single settings file (sm64config.txt): readable text, "name = value" with comments. It is written in full when the menu is closed and when leaving.
 * ------------------------------------------------------------------------------------------------------------------------------------------ */

static char sCfgName[40] = CTRL_FILE;
static int sSawNew; /* the file had at least one setting of the new format (if not, it is an old one and gets migrated) */


static const char *const sRowKey[OPT_COUNT] = {
    "fps_limit", "frame_pacing", "fps_counter", "show_sound_cpu", "object_distance", "far_distance", "object_culling", "tv_output", "tv_aspect", "tv_width", "tv_height", "tv_shift_y", "online_character", "texture_pack", "screen_aspect", "invert_camera_x", "invert_camera_y",
    "center_camera", "smooth_c_camera", "stick_response",
    "stay_in_level_after_star", "pause_anywhere", "skip_intro", "exit_course_anytime", "keep_cap", "no_fall_damage", "infinite_lives",
    "enemy_bouncing", "improved_hanging", "improved_swimming", "skip_act_select", "character_movesets",
    "hud_4_3", "always_show_health", "hide_hud", "fast_text", NULL,
};
static const char *const sBindKey[NUM_BINDS] = {
    "a_button", "b_button", "start", "l_trigger", "r_trigger", "z_trigger", "c_up", "c_down", "c_left", "c_right",
};
static const char *const sBindKeyOld[NUM_BINDS] = { /* names from the old sm64config.txt (the value was the numeric mask) */
    "key_a", "key_b", "key_start", "key_l", "key_r", "key_z", "key_cup", "key_cdown", "key_cleft", "key_cright",
};
/* other names accepted when reading physical buttons */
static const struct { const char *name; unsigned int mask; } sPhysAlias[] = {
    { "L", PSP_CTRL_LTRIGGER }, { "R", PSP_CTRL_RTRIGGER }, { "L Trigger", PSP_CTRL_LTRIGGER }, { "R Trigger", PSP_CTRL_RTRIGGER },
    { "Up", PSP_CTRL_UP }, { "Down", PSP_CTRL_DOWN }, { "Left", PSP_CTRL_LEFT }, { "Right", PSP_CTRL_RIGHT },
};

static const char *const *psp_opt_texts(int row) {
    switch (row) {
        case OPT_FPSCAP: return sFpsTxt;
        case OPT_PACING: return sPacingTxt;
        case OPT_SHOWFPS: return sFpsCtrTxt;
        case OPT_SOUNDCPU: return sOnOffTxt;
        case OPT_OBJDIST: return sObjTxt;
        case OPT_FARDIST: return sFarTxt;
        case OPT_CULLOBJ: return sCullTxt;
        case OPT_CAMINVX: case OPT_CAMINVY: case OPT_CAMCENTER: case OPT_CAMSMOOTH: return sOnOffTxt;
        case OPT_STICKRESP: return sStickTxt;
        case OPT_TEXPACK: return psp_opt_texpacks();
        case OPT_TVOUT: return sTvTxt;
        case OPT_TVASPECT: return sTvAspTxt;
        case OPT_SCREEN43: return sScrAspTxt;
        case OPT_TVAREA:
        case OPT_TVAREAY: return sTvAreaTxt;
        case OPT_TVSHIFT: return sTvShiftTxt;
        case OPT_NETCHAR: return sCharTxt;
        case OPT_GP_STAR: case OPT_GP_PAUSE: case OPT_GP_INTRO: case OPT_GP_EXIT: case OPT_GP_CAP: case OPT_GP_NOFALL: case OPT_GP_LIVES:
        case OPT_GP_BOUNCE: case OPT_GP_HANG: case OPT_GP_SWIM: case OPT_GP_SKIPACT: case OPT_GP_MOVESET:
        case OPT_GP_HUD43: case OPT_GP_HPBAR: case OPT_GP_NOHUD: case OPT_GP_FASTTEXT: return sOnOffTxt;
        default: return NULL;
    }
}

static int psp_ci_eq(const char *a, const char *b) {
    for (; *a != '\0' && *b != '\0'; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 0;
    }
    return *a == *b;
}

static char *psp_trim(char *s) {
    char *e;
    while (*s == ' ' || *s == '\t') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = '\0';
    return s;
}

/* integer at the start of the text (nothing odd: "abc" is not valid); returns 0 if it is not a number */
static int psp_parse_int(const char *s, int *out) {
    char *end;
    long v = strtol(s, &end, 10);
    if (end == s || (*end != '\0' && *end != ' ' && *end != '\t')) {
        return 0;
    }
    *out = (int) v;
    return 1;
}

/* "Cross", "Circle/L Trig", "None" or (old file) a number -> button mask. Returns 0 if not understood. */
static int psp_opt_parse_mask(char *v, unsigned int *out) {
    unsigned int m = 0;
    if (v[0] >= '0' && v[0] <= '9') {
        *out = (unsigned int) strtoul(v, NULL, 10) & BINDABLE;
        return 1;
    }
    for (;;) {
        char *sep = strchr(v, '/');
        char *t;
        int i, found = 0;
        if (sep != NULL) *sep = '\0';
        t = psp_trim(v);
        if (t[0] != '\0' && !psp_ci_eq(t, "none")) {
            for (i = 0; i < NUM_PHYS && !found; i++) {
                if (psp_ci_eq(t, sPhys[i].name)) { m |= sPhys[i].mask; found = 1; }
            }
            for (i = 0; i < (int) (sizeof(sPhysAlias) / sizeof(sPhysAlias[0])) && !found; i++) {
                if (psp_ci_eq(t, sPhysAlias[i].name)) { m |= sPhysAlias[i].mask; found = 1; }
            }
            if (!found) return 0;
        }
        if (sep == NULL) break;
        v = sep + 1;
    }
    *out = m;
    return 1;
}

/* a file line: "name = value  # comment" (also "name value", like the old file); [sections] and comments are skipped */
static int sCfgGameplay; /* reading the [Gameplay] section: its keys share names with the room rules in [Multiplayer] (skip_intro, pause_anywhere) */
static void psp_cfg_line(char *line) {
    char *c = strchr(line, '#');
    char *key, *val, *eq;
    int i, v;

    if (c != NULL) *c = '\0';
    line = psp_trim(line);
    if (line[0] == '[') {
        sCfgGameplay = psp_ci_eq(line, "[gameplay]");
        return;
    }
    if (line[0] == '\0') {
        return;
    }
    eq = strchr(line, '=');
    if (eq != NULL) {
        *eq = '\0';
        val = eq + 1;
    } else {
        val = line;
        while (*val != '\0' && *val != ' ' && *val != '\t') val++;
        if (*val != '\0') *val++ = '\0';
    }
    key = psp_trim(line);
    val = psp_trim(val);
    for (c = key; *c != '\0'; c++) {
        if (*c >= 'A' && *c <= 'Z') *c += 32;
    }

    if (strcmp(key, "tv_area") == 0) { /* old name (a single value for width and height): read as both */
        v = atoi(val);
        if (v >= 50 && v <= 100) {
            sVal[OPT_TVAREA] = sVal[OPT_TVAREAY] = (v < TV_AREA_MIN) ? 0 : (v - TV_AREA_MIN);
            sSawNew = 1;
        }
        return;
    }
    for (i = 0; i < OPT_RESET; i++) {
        if (OPT_IS_GP(i) != sCfgGameplay) {
            continue; /* (the Gameplay keys are only read inside [Gameplay], the rest only outside it) */
        }
        if (strcmp(key, sRowKey[i]) == 0) {
            const char *const *t = psp_opt_texts(i);
            for (v = 0; v < sCount[i]; v++) {
                if (psp_ci_eq(val, t[v])) {
                    sVal[i] = v;
                    sSawNew = 1;
                    break;
                }
            }
            if (i == OPT_NETCHAR && psp_ci_eq(val, "toad")) {
                sVal[i] = PSP_CHAR_TOAD; /* (the red Toad of earlier versions is Blue Toad now) */
                sSawNew = 1;
            }
            /* "Unlimited" (no longer exists) from an earlier sm64config.txt becomes 300 % */
            if ((i == OPT_OBJDIST || i == OPT_FARDIST) && psp_ci_eq(val, "unlimited")) {
                sVal[i] = DIST_ROW_MAX;
                sSawNew = 1;
            }
            return;
        }
    }
    if (strcmp(key, "music_volume") == 0 || strcmp(key, "effects_volume") == 0) {
        if (psp_parse_int(val, &v)) {
            v = (v < 0) ? 0 : ((v > 100) ? 100 : v);
            if (key[0] == 'm') sMusic = v; else sSfx = v;
            sSawNew = 1;
        }
        return;
    }
#if PSP_NETPLAY
    for (i = 0; i < PSP_NP_SET_COUNT; i++) {
        if (strcmp(key, sHsKey[i]) == 0) {
            for (v = 0; v < sHsCount[i]; v++) {
                if (psp_ci_eq(val, sHsCfg[i][v])) {
                    sHs[i] = v;
                    break;
                }
            }
            return;
        }
    }
#endif
    if (strcmp(key, "stick_deadzone") == 0 || strcmp(key, "deadzone") == 0) {
        if (psp_parse_int(val, &v)) {
            configDeadzone = (unsigned int) ((v < 0) ? 0 : ((v > DEAD_MAX) ? DEAD_MAX : v));
            if (key[0] == 's') sSawNew = 1;
        }
        return;
    }
    for (i = 0; i < NUM_BINDS; i++) {
        if (strcmp(key, sBindKey[i]) == 0 || strcmp(key, sBindKeyOld[i]) == 0) {
            unsigned int m;
            if (psp_opt_parse_mask(val, &m)) {
                *sBind[i].mask = m;
                if (key[0] != 'k') sSawNew = 1;
            }
            return;
        }
    }
}

/* A, B, Start and R cannot be left without a button (they are used to play, pause and open this menu): a file with "None" there gets corrected. */
static void psp_opt_sanitize_controls(void) {
    int i;
    for (i = 0; i < NUM_BINDS; i++) {
        *sBind[i].mask &= BINDABLE;
        if (*sBind[i].mask == 0 && (i <= 2 || i == 4)) {
            *sBind[i].mask = sBind[i].def;
        }
    }
    if (configKeyA & configKeyB) { /* (a hand-edited file: the menus confirm with A and go back with B, so they can't share a button) */
        configKeyA = sBind[0].def;
        configKeyB = sBind[1].def;
    }
}

static void psp_cfg_put(FILE *f, const char *key, const char *val, const char *comment) {
    char buf[96];
    snprintf(buf, sizeof(buf), "%s = %s", key, val);
    if (comment != NULL) {
        fprintf(f, "%-34s # %s\n", buf, comment);
    } else {
        fprintf(f, "%s\n", buf);
    }
}

void psp_options_save_file(const char *filename) {
    char path[FS_MAX_PATH];
    char tmpPath[FS_MAX_PATH + 8];
    char num[16], names[48];
    FILE *f;
    int i;
    static const char *const sComment[OPT_COUNT] = {
        "30 or 60",
        "Keep FPS (always aim for the FPS limit) or Keep Speed (drop FPS to keep the game speed)",
        "Off or On (frames per second on screen)",
        "Off or On (shows on the pause screen which processor mixes the audio)",
        "100%, 150%, 200%, 250% or 300% (how far away objects stay active)",
        "100%, 150%, 200%, 250% or 300% (how far you see)",
        "Original or Vertical (Vertical also hides objects above / below the view)",
        "Off, 240p, 480i or 480p (PSP slim/3000 with a video cable; applies right away; 480p asks you to confirm)",
        "4:3 (the original 4:3 view) or 16:9 (the widescreen view); both fill the video frame, so set the TV to its matching 4:3 / 16:9 mode",
        "60% to 100%, in steps of 1% (how much of the TV frame WIDTH the picture uses; lower it if your TV cuts off the left / right edges)",
        "60% to 100%, in steps of 1% (how much of the TV frame HEIGHT the picture uses; lower it if your TV cuts off the top / bottom edges; if the picture looks squashed, adjust it against the width)",
        "-60 to 60 (moves the picture vertically inside the TV frame, in lines of the 480-line signal; positive = down, negative = up; it needs room, so lower TV Height first)",
        "Mario, Luigi, Blue Toad, Yellow Toad, Waluigi or Wario (who you play as in a Multiplayer room)",
        "Off or the name of a folder inside texpacks, next to the EBOOT (a texture pack for the PC ports: its PNGs, as downloaded)",
        "16:9 or 4:3 (4:3: the original N64 view in the middle of the PSP screen, with black bars at the sides; with the TV output on, tv_aspect is used instead)",
        "Off or On (C-Left / C-Right turn the camera the other way, and so does the stick in the C-Up view; an idea from SM64 Plus by MorsGames)",
        "Off or On (up and down are swapped in the C-Up view; an idea from SM64 Plus by MorsGames)",
        "Off or On (Triangle, the N64's L, puts the camera behind Mario; an idea from SM64 Plus by MorsGames)",
        "Off or On (holding C-Left / C-Right turns the camera smoothly instead of in steps; an idea from SM64 Plus by MorsGames)",
        "Original or Precise (Precise: Mario runs at full speed only with the stick pushed almost all the way, so small moves are easier)",
        "Off or On (after a star you dance and stay in the level; Bowser's levels always end)",
        "Off or On (START also pauses at doors, in fade-ins and in scenes like a star dance; never with a message open)",
        "Off or On (no Lakitu opening and no Bowser message when a new file starts)",
        "Off or On (Exit Course on the pause screen at any moment, not only standing still)",
        "Off or On (Klepto, Ukiki and the wind don't take Mario's cap)",
        "Off or On (long falls don't hurt or stun Mario; an idea from SM64 Plus by MorsGames)",
        "Off or On (dying never costs a life, so there is no Game Over; an idea from SM64 Plus by MorsGames)",
        "Off or On (hold A when you land on an enemy to bounce higher; not in Multiplayer rooms; an idea from SM64 Plus by MorsGames)",
        "Off or On (Mario hangs from ceiling grates without holding A and moves faster; A or B lets go; not in Multiplayer rooms; an idea from SM64 Plus by MorsGames)",
        "Off or On (holding A keeps Mario doing fast strokes; not in Multiplayer rooms; an idea from SM64 Plus by MorsGames)",
        "Off or On (entering a course starts the first star you don't have yet; with all six, the act select shows as usual; not in Multiplayer rooms; an idea from SM64 Plus by MorsGames)",
        "Off or On (Luigi jumps higher and can flutter, the Toads are lighter and faster, Wario is heavier, Waluigi is a bit of both; in a room the host's rule decides; an idea from sm64coopdx)",
        "Off or On (the HUD in its original 4:3 place instead of at the edges of the wide screen)",
        "Off or On (the health meter stays on screen even when it is full; an idea from SM64 Plus by MorsGames)",
        "Off or On (no lives, coins, stars or health on screen; the pause screen still shows them; an idea from SM64 Plus by MorsGames)",
        "Off or On (message boxes open, turn their pages and close faster; the text itself is the same)",
        NULL,
    };
    static const char *const sBindComment[NUM_BINDS] = {
        NULL, NULL, NULL, "(unused in the game)", "opens the Options menu on the pause screen", "either button works", NULL, NULL, NULL, NULL,
    };

    if (filename != NULL && filename[0] != '\0') {
        snprintf(sCfgName, sizeof(sCfgName), "%s", filename);
    }
    fs_resolve_path(path, sizeof(path), sCfgName);
    fs_prepare_parent_path(sCfgName);
    /* Crash-safe write: everything goes to "<file>.tmp" and replaces the real file only once it is complete (see the end of this function). */
    if (snprintf(tmpPath, sizeof(tmpPath), "%s.tmp", path) >= (int) sizeof(tmpPath)) {
        tmpPath[0] = '\0';
    }
    f = fopen(tmpPath[0] ? tmpPath : path, "w");
    if (f == NULL) {
        return;
    }
    fprintf(f, "# Super Mario 64 for PSP - settings\n"
               "#\n"
               "# Everything here can be changed in the game: press R on the pause screen to open the Options menu.\n"
               "# The file is read when the game starts and rewritten when you close the menu or exit the game.\n"
               "# You can also edit it by hand: one \"name = value\" per line, and everything after a # is a comment.\n"
               "# Lines that are missing or have a value that isn't understood keep their default.\n"
               "\n[Graphics]\n");
    {
        /* one section per Options tab (Graphics, TV, Packs, Audio, Controls, Gameplay, Multiplayer). Loading does not depend on the section
         * (an older file, with everything under [Graphics], still loads), except for [Gameplay]: see psp_cfg_line. */
        static const u8 sGfxRows[] = { OPT_FPSCAP, OPT_PACING, OPT_SHOWFPS, OPT_OBJDIST, OPT_FARDIST, OPT_CULLOBJ, OPT_SCREEN43 };
        static const u8 sTvRows[] = { OPT_TVOUT, OPT_TVASPECT, OPT_TVAREA, OPT_TVAREAY, OPT_TVSHIFT };
        for (i = 0; i < (int) sizeof(sGfxRows); i++) {
            psp_cfg_put(f, sRowKey[sGfxRows[i]], psp_opt_texts(sGfxRows[i])[sVal[sGfxRows[i]]], sComment[sGfxRows[i]]);
        }
        fprintf(f, "\n[TV]\n");
        for (i = 0; i < (int) sizeof(sTvRows); i++) {
            psp_cfg_put(f, sRowKey[sTvRows[i]], psp_opt_texts(sTvRows[i])[sVal[sTvRows[i]]], sComment[sTvRows[i]]);
        }
    }
    fprintf(f, "\n[Packs]\n");
    psp_cfg_put(f, sRowKey[OPT_TEXPACK], psp_opt_texts(OPT_TEXPACK)[sVal[OPT_TEXPACK]], sComment[OPT_TEXPACK]);
    fprintf(f, "\n[Audio]\n");
    snprintf(num, sizeof(num), "%d", sMusic);
    psp_cfg_put(f, "music_volume", num, "0 to 100 (100 = original volume)");
    snprintf(num, sizeof(num), "%d", sSfx);
    psp_cfg_put(f, "effects_volume", num, "0 to 100 (100 = original volume)");
    psp_cfg_put(f, sRowKey[OPT_SOUNDCPU], psp_opt_texts(OPT_SOUNDCPU)[sVal[OPT_SOUNDCPU]], sComment[OPT_SOUNDCPU]);
    fprintf(f, "\n[Controls]\n"
               "# PSP buttons: Cross, Circle, Square, Triangle, L Trig, R Trig, Select, Start, D-Up, D-Down, D-Left, D-Right\n"
               "# A Nintendo 64 button can use two PSP buttons if you join them with / (for example Circle/L Trig).\n"
               "# A Button, B Button, Start and R Trigger can't be None.\n");
    for (i = 0; i < NUM_BINDS; i++) {
        psp_opt_mask_text(*sBind[i].mask, names, sizeof(names));
        psp_cfg_put(f, sBindKey[i], names, sBindComment[i]);
    }
    snprintf(num, sizeof(num), "%u", configDeadzone);
    psp_cfg_put(f, "stick_deadzone", num, "0 to 80 (how far the stick must move before it counts)");
    {
        static const u8 sCtrlRows[] = { OPT_STICKRESP, OPT_CAMINVX, OPT_CAMINVY, OPT_CAMCENTER, OPT_CAMSMOOTH }; /* (the menu's order) */
        for (i = 0; i < (int) sizeof(sCtrlRows); i++) {
            psp_cfg_put(f, sRowKey[sCtrlRows[i]], psp_opt_texts(sCtrlRows[i])[sVal[sCtrlRows[i]]], sComment[sCtrlRows[i]]);
        }
    }
    fprintf(f, "\n[Gameplay]\n"
               "# All Off is the original game. In a Multiplayer room the room's rules decide instead.\n");
    for (i = 0; i < (int) sizeof(sPgGameplay) + (int) sizeof(sPgDisplay); i++) { /* (the menu's order: Gameplay, then the HUD page) */
        const int row = (i < (int) sizeof(sPgGameplay)) ? sPgGameplay[i] : sPgDisplay[i - (int) sizeof(sPgGameplay)];
        if (OPT_IS_GP(row)) {
            psp_cfg_put(f, sRowKey[row], psp_opt_texts(row)[sVal[row]], sComment[row]);
        }
    }
#if PSP_NETPLAY
    {
        static const char *const sHsComment[PSP_NP_SET_COUNT] = {
            "Off or On (the other player's name over its head)",
            "Non-solid, Solid or Friendly Fire (Solid: players push and knock each other back; Friendly Fire: their attacks also hurt)",
            "Weak, Normal or Too much (how far a hit from the other player throws you)",
            "Leave Level, Stay in Level or Non-Stop (what happens after a star: the normal exit, a dance and you stay, or no dance at all)",
            "Off or On (a player who dies floats to the other one in a bubble and comes back when it is popped)",
            "Off or On (no opening and no Bowser message at the castle door when a new file is started in a room)",
            "Off or On (START also pauses at doors, in fade-ins and in scenes like a star dance; never with a message open)",
            "Off or On (each character moves a bit differently: Luigi jumps higher, the Toads are faster, Wario is heavier; an idea from sm64coopdx)",
        };
        fprintf(f, "\n[Multiplayer]\n");
        psp_cfg_put(f, sRowKey[OPT_NETCHAR], psp_opt_texts(OPT_NETCHAR)[sVal[OPT_NETCHAR]], sComment[OPT_NETCHAR]);
        fprintf(f, "# The rules of the rooms you host (file select: SELECT, Host a Game). Whoever joins plays by the host's rules.\n");
        for (i = 0; i < PSP_NP_SET_COUNT; i++) {
            psp_cfg_put(f, sHsKey[i], sHsCfg[i][sHs[i]], sHsComment[i]);
        }
    }
#endif
    {
        const int werr = ferror(f);
        fclose(f);
        if (tmpPath[0]) {
            if (werr) {
                sceIoRemove(tmpPath); /* incomplete: the real file stays as it was */
            } else {
                sceIoRemove(path);
                if (sceIoRename(tmpPath, path) < 0) {
                    /* the rename was refused: write the file directly instead (the previous behaviour) */
                    FILE *g = fopen(path, "w");
                    if (g != NULL) {
                        FILE *src = fopen(tmpPath, "r");
                        if (src != NULL) {
                            char chunk[256];
                            size_t n;
                            while ((n = fread(chunk, 1, sizeof(chunk), src)) > 0) {
                                fwrite(chunk, 1, n, g);
                            }
                            fclose(src);
                        }
                        fclose(g);
                        sceIoRemove(tmpPath);
                    }
                }
            }
        }
    }
}

void psp_options_load_file(const char *filename) {
    char path[FS_MAX_PATH];
    char line[200];
    FILE *f;

    if (filename != NULL && filename[0] != '\0') {
        snprintf(sCfgName, sizeof(sCfgName), "%s", filename);
    }
    sInit = 1;
    sSawNew = 0;
    sCfgGameplay = 0;
    fs_resolve_path(path, sizeof(path), sCfgName);
    f = fopen(path, "r");
    if (f == NULL && strcmp(path, sCfgName) != 0) {
        f = fopen(sCfgName, "r");
    }
    if (f == NULL) {
        /* a write that stopped between removing the old file and renaming the new one leaves the complete copy as "<file>.tmp" */
        char tmpPath[FS_MAX_PATH + 8];
        if (snprintf(tmpPath, sizeof(tmpPath), "%s.tmp", path) < (int) sizeof(tmpPath)) {
            f = fopen(tmpPath, "r");
        }
    }
    if (f != NULL) {
        while (fgets(line, sizeof(line), f) != NULL) {
            psp_cfg_line(line);
        }
        fclose(f);
    }
    if (!sSawNew) {
        psp_opt_load_legacy(); /* old installation: the graphics settings were in sm64_options.txt */
    }
    psp_opt_sanitize_controls();
    psp_opt_apply();
    if (!sSawNew) {
        psp_options_save_file(sCfgName); /* creates the file (or converts it to the new format) */
    }
}

/* mask -> physical button names in the menu's language */
static const char *psp_opt_phys_disp(int i) {
    return LT(sTrPhys[i]);
}

static void psp_opt_mask_disp(unsigned int mask, char *out, int max) {
    int i, n = 0;
    out[0] = '\0';
    for (i = 0; i < NUM_PHYS; i++) {
        if (mask & sPhys[i].mask) {
            n += snprintf(out + n, max - n, "%s%s", n ? "/" : "", psp_opt_phys_disp(i));
            if (n >= max - 1) {
                return;
            }
        }
    }
    if (n == 0) {
        snprintf(out, max, "%s", LT(sTrNone));
    }
}

#if defined(VERSION_JP) || defined(VERSION_SH)
/* game font codes for the kana U+3041..U+30FF (0 = does not exist); they come from charmap.txt */
/* (careful: some codes exist in charmap.txt but have no glyph in the font, and drawing one closes the game. The katakana wo is one of them: Japanese
 * texts use the hiragana wo instead, as the game's own dialogs do) */
static const u8 sKana[191] = {
    0xA5, 0x40, 0xA6, 0x41, 0xA7, 0x42, 0xA0, 0x43, 0xA8, 0x44, 0x45, 0x00,
    0x46, 0x00, 0x47, 0x00, 0x48, 0x00, 0x49, 0x00, 0x4A, 0x00, 0x4B, 0x00,
    0x4C, 0x00, 0x4D, 0x00, 0x4E, 0x00, 0x4F, 0x00, 0x50, 0x00, 0xA1, 0x51,
    0x00, 0x52, 0x00, 0x53, 0x00, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x00,
    0x00, 0x5A, 0x00, 0x00, 0x5B, 0x00, 0x00, 0x5C, 0x00, 0x00, 0x5D, 0x00,
    0x00, 0x5E, 0x5F, 0x60, 0x61, 0x62, 0xA2, 0x63, 0xA3, 0x64, 0xA4, 0x65,
    0x66, 0x67, 0x68, 0x69, 0x6A, 0x00, 0x6B, 0x00, 0x00, 0x6C, 0x6D, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF0, 0xF1, 0x00, 0x00, 0x00, 0x00,
    0xD5, 0x70, 0xD6, 0x71, 0xD7, 0x72, 0xD0, 0x73, 0xD8, 0x74, 0x75, 0x00,
    0x76, 0x00, 0x77, 0x00, 0x78, 0x00, 0x79, 0x00, 0x7A, 0x00, 0x7B, 0x00,
    0x7C, 0x00, 0x7D, 0x00, 0x7E, 0x00, 0x7F, 0x00, 0x80, 0x00, 0xD1, 0x81,
    0x00, 0x82, 0x00, 0x83, 0x00, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x00,
    0x00, 0x8A, 0x00, 0x00, 0x8B, 0x00, 0x00, 0x8C, 0x00, 0x00, 0x8D, 0x00,
    0x00, 0x8E, 0x8F, 0x90, 0x91, 0x92, 0xD2, 0x93, 0xD3, 0x94, 0xD4, 0x95,
    0x96, 0x97, 0x98, 0x99, 0x9A, 0x00, 0x9B, 0x00, 0x00, 0x9C, 0x9D, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFC, 0x9F, 0x00, 0x00, 0x00,
};

/* A kana with dakuten (゛) or handakuten (゜) is the mark (0xF0 / 0xF1) followed by the base kana; returns the offset to the base (1 or 2) or 0 */
static int psp_opt_kana_mark(u32 cp) {
    u32 k = cp;
    if (k >= 0x30A1) k -= 0x60; /* katakana -> equivalent hiragana */
    if ((k >= 0x304C && k <= 0x3062 && !(k & 1)) || k == 0x3065 || k == 0x3067 || k == 0x3069
        || k == 0x3070 || k == 0x3073 || k == 0x3076 || k == 0x3079 || k == 0x307C) {
        return 1;
    }
    if (k == 0x3071 || k == 0x3074 || k == 0x3077 || k == 0x307A || k == 0x307D) {
        return 2;
    }
    return 0;
}
#endif

#if defined(VERSION_JP) || defined(VERSION_SH)
/* The JP / Shindou font only has the plain capital letters: the Latin-1 letters with marks (a-acute, n-tilde, u-diaeresis...) are written as their base letter.
 * 0 = not a letter. Index: code point - 0xC0. */
static char psp_opt_fold(u32 cp) {
    static const char sFold[65] = "AAAAAAACEEEEIIIIDNOOOOO\0OUUUUYTSAAAAAAACEEEEIIIIDNOOOOO\0OUUUUYTY"; /* (64 letters and the end mark) */
    return (cp >= 0xC0 && cp <= 0xFF) ? sFold[cp - 0xC0] : 0;
}
#endif

/* UTF-8 text -> game text codes (those of the version being compiled): letters, numbers, a few symbols, and depending on the version accented letters
 * (EU) or kana (JP / Shindou). What does not exist in the font becomes a space. */
static void psp_opt_str(u8 *dst, const char *src, int max) {
    int n = 0;
    while (*src != '\0' && n < max - 3) {
        u32 cp = (u8) *src++;
        u8 d = 0x9E; /* space */
        if (cp >= 0xC0 && cp < 0xE0 && (*src & 0xC0) == 0x80) {
            cp = ((cp & 0x1F) << 6) | ((u8) *src++ & 0x3F);
        } else if (cp >= 0xE0 && cp < 0xF0 && (src[0] & 0xC0) == 0x80 && (src[1] & 0xC0) == 0x80) {
            cp = ((cp & 0x0F) << 12) | (((u8) src[0] & 0x3F) << 6) | ((u8) src[1] & 0x3F);
            src += 2;
        }
        if (cp >= '0' && cp <= '9') d = (u8) (cp - '0');
        else if (cp >= 'A' && cp <= 'Z') d = (u8) (cp - 'A' + 0x0A);
#if defined(VERSION_JP) || defined(VERSION_SH)
        /* button icons (GA / GB / GR): the Japanese font has kana at those codes, so plain letters there */
        else if (cp == 0x01) d = 0x0A;
        else if (cp == 0x02) d = 0x0B;
        else if (cp == 0x03) d = 0x0A + ('R' - 'A');
#else
        /* button icons (GA / GB / GR): the bold letters the game's own dialogs use for its buttons */
        else if (cp == 0x01) d = 0x54;
        else if (cp == 0x02) d = 0x55;
        else if (cp == 0x03) d = 0x58;
#endif
        /* punctuation every version's dialog font has (it used to come out as a space) */
        else if (cp == '(') d = 0xE1;
        else if (cp == ')') d = 0xE3;
        else if (cp == '!') d = 0xF2;
        else if (cp == '?') d = 0xF4;
        else if (cp == ',') d = 0x6F;
        else if (cp == '~') d = 0xF7;
#if defined(VERSION_JP) || defined(VERSION_SH)
        /* the Japanese font only has UPPERCASE letters (no lowercase, ':' or apostrophe: a nonexistent glyph closes the game) */
        else if (cp >= 'a' && cp <= 'z') d = (u8) (cp - 'a' + 0x0A);
        else if (cp == '-') d = 0x9F;
        else if (cp == '%') d = 0xF3;
        else if (psp_opt_fold(cp) != 0) d = (u8) (psp_opt_fold(cp) - 'A' + 0x0A);
#else
        else if (cp >= 'a' && cp <= 'z') d = (u8) (cp - 'a' + 0x24);
        else if (cp == '-') d = 0x9F;
        else if (cp == '%') d = 0xF3;
        else if (cp == ':') d = 0xE6;
        else if (cp == '\'') d = 0x3E;
#endif
#if defined(VERSION_JP) || defined(VERSION_SH)
        /* JP / Shindou: the period '.' does not advance and the slash '/' is another character; kana go by table */
        else if (cp == '/') d = 0xFC;
        else if (cp == '.') d = 0x9E;
        else if (cp == 0x30FC) d = 0x9F;
        else if (cp >= 0x3041 && cp <= 0x30FF) {
            const int mk = psp_opt_kana_mark(cp);
            if (mk) {
                dst[n++] = (mk == 1) ? 0xF0 : 0xF1;
                cp -= (u32) mk;
            }
            d = sKana[cp - 0x3041];
            if (d == 0) d = 0x9E;
        }
#else
        else if (cp == '.') d = 0x3F;
        else if (cp == '/') d = 0xD3; /* (the port's slash: 0xD0 is the game's wide space) */
        else if (cp == '&') d = 0xE5;
        else if (cp == '>') d = 0x53;
        else if (cp == '<') d = 0x52;
#ifdef VERSION_EU
        /* accented letters of the European font (codes from ingame_menu.h); in US they are written without accents */
        else if (cp == 0xE0) d = 0x60;
        else if (cp == 0xE2) d = 0x61;
        else if (cp == 0xE4) d = 0x62;
        else if (cp == 0xC4) d = 0x66;
        else if (cp == 0xE8) d = 0x70;
        else if (cp == 0xEA) d = 0x71;
        else if (cp == 0xEB) d = 0x72;
        else if (cp == 0xE9) d = 0x73;
        else if (cp == 0xC9) d = 0x77;
        else if (cp == 0xF9) d = 0x80;
        else if (cp == 0xFB) d = 0x81;
        else if (cp == 0xFC) d = 0x82;
        else if (cp == 0xDC) d = 0x86;
        else if (cp == 0xF4) d = 0x91;
        else if (cp == 0xF6) d = 0x92;
        else if (cp == 0xD6) d = 0x96;
        else if (cp == 0xEE) d = 0xA1;
        else if (cp == 0xEF) d = 0xA2;
        else if (cp == 0xDF) d = 0xEC;
        else if (cp == 0xE7) d = 0xEE;
        /* the extra Spanish letters (ingame_menu.c, PSP_FONT_X_FIRST) */
        else if (cp == 0xE1) d = 0x40;
        else if (cp == 0xED) d = 0x42;
        else if (cp == 0xF3) d = 0x43;
        else if (cp == 0xFA) d = 0x44;
        else if (cp == 0xF1) d = 0x45;
        else if (cp == 0xC1) d = 0x47;
        else if (cp == 0xCD) d = 0x49;
        else if (cp == 0xD3) d = 0x4A;
        else if (cp == 0xDA) d = 0x4B;
        else if (cp == 0xD1) d = 0x4C;
        else if (cp == 0xBF) d = 0x4E;
        else if (cp == 0xA1) d = 0x4F;
#else
        /* the extra Spanish letters (ingame_menu.c, PSP_FONT_X_FIRST); the rest of the accents are written without them */
        else if (cp == 0xE1) d = 0x40;
        else if (cp == 0xE9) d = 0x41;
        else if (cp == 0xED) d = 0x42;
        else if (cp == 0xF3) d = 0x43;
        else if (cp == 0xFA) d = 0x44;
        else if (cp == 0xF1) d = 0x45;
        else if (cp == 0xFC) d = 0x46;
        else if (cp == 0xC1) d = 0x47;
        else if (cp == 0xC9) d = 0x48;
        else if (cp == 0xCD) d = 0x49;
        else if (cp == 0xD3) d = 0x4A;
        else if (cp == 0xDA) d = 0x4B;
        else if (cp == 0xD1) d = 0x4C;
        else if (cp == 0xDC) d = 0x4D;
        else if (cp == 0xBF) d = 0x4E;
        else if (cp == 0xA1) d = 0x4F;
        else if (cp == 0xE0 || cp == 0xE2 || cp == 0xE4) d = 0x24;
        else if (cp == 0xC4) d = 0x0A;
        else if (cp >= 0xE8 && cp <= 0xEB) d = 0x28;
        else if (cp == 0xC9) d = 0x0E;
        else if (cp == 0xF9 || cp == 0xFB || cp == 0xFC) d = 0x38;
        else if (cp == 0xDC) d = 0x1E;
        else if (cp == 0xF4 || cp == 0xF6) d = 0x32;
        else if (cp == 0xD6) d = 0x18;
        else if (cp == 0xEE || cp == 0xEF) d = 0x2C;
        else if (cp == 0xE7) d = 0x26;
        else if (cp == 0xDF) d = 0x36;
#endif
#endif
        dst[n++] = d;
    }
    dst[n] = 0xFF; /* terminador */
}

/* width in pixels of an already converted text, same as each version's print_generic_string draws it */
extern u8 gDialogCharWidths[256];
static s16 psp_opt_width(const u8 *str) {
    int w = 0;
    for (; *str != 0xFF; str++) {
#if defined(VERSION_JP) || defined(VERSION_SH)
        if (*str == 0xF0 || *str == 0xF1) continue; /* dakuten / handakuten: zero-width marks */
        w += (*str == 0x9E) ? 5 : 10;
#else
        w += gDialogCharWidths[*str];
#endif
    }
    return (s16) w;
}

/* text centered at x with black shadow, white (col 0), red (col 1) or grey (col 2, disabled row); and measured from the bottom as in the dialogs */
static void psp_opt_text(s16 x, s16 y, const char *txt, int col) {
    u8 buf[96];
    s16 tx;

    psp_opt_str(buf, txt, sizeof(buf));
    tx = x - (psp_opt_width(buf) / 2);
    gDPSetEnvColor(gDisplayListHead++, 0, 0, 0, sTextA);
    print_generic_string(tx + 1, y - 1, buf);
    if (col == 2) {
        gDPSetEnvColor(gDisplayListHead++, 120, 120, 120, sTextA);
    } else if (col == 3) {
        gDPSetEnvColor(gDisplayListHead++, 150, 95, 95, sTextA); /* the cursor on a greyed-out row: still grey, with a touch of the selection red */
    } else if (col) {
        gDPSetEnvColor(gDisplayListHead++, 255, 32, 32, sTextA);
    } else {
        gDPSetEnvColor(gDisplayListHead++, 255, 255, 255, sTextA);
    }
    print_generic_string(tx, y, buf);
}

/* filled rectangle with the dialog box (130 x 80 base) */
static void psp_opt_box(s16 x, s16 ytop, s16 w, s16 h, u8 r, u8 g, u8 b, u8 a) {
    create_dl_translation_matrix(MENU_MTX_PUSH, x, ytop, 0);
    create_dl_scale_matrix(MENU_MTX_NOPUSH, w / 130.0f, h / 80.0f, 1.0f);
    gDPSetEnvColor(gDisplayListHead++, r, g, b, (u8) ((u32) a * sTextA / 255));
    gSPDisplayList(gDisplayListHead++, dl_draw_text_bg_box);
    gSPPopMatrix(gDisplayListHead++, G_MTX_MODELVIEW);
}

#if defined(VERSION_JP) || defined(VERSION_SH)
/* 6 px white triangle made with stacked 2 px boxes: dir 0 = left, 1 = right, 2 = up, 3 = down; (x, ytop) = top-left corner */
static void psp_opt_tri(int dir, s16 x, s16 ytop) {
    int k;
    for (k = 0; k < 5; k++) {
        const int step = (k < 3) ? k : (4 - k); /* 0 1 2 1 0 */
        if (dir <= 1) { /* 5 rows of 2 px: widths 2 4 6 4 2 */
            const int w = 2 * (step + 1);
            psp_opt_box((dir == 0) ? (x + 6 - w) : x, ytop - 2 * k, w, 2, 255, 255, 255, 255);
        } else if (k < 3) { /* 3 rows of 2 px */
            const int w = 2 * ((dir == 2) ? (k + 1) : (3 - k));
            psp_opt_box(x + 3 - w / 2, ytop - 2 * k, w, 2, 255, 255, 255, 255);
        }
    }
}
#endif

static int psp_opt_row_index(const u8 *rows, int n, int row) {
    int i;
    for (i = 0; i < n; i++) {
        if (rows[i] == row) {
            return i;
        }
    }
    return 0;
}

static const u8 *psp_opt_page_rows(int *n) {
    switch (sPage) {
        case PG_VIDEO: *n = (int) sizeof(sPgVideo); return sPgVideo;
        case PG_AUDIO: *n = (int) sizeof(sPgAudio); return sPgAudio;
        case PG_CTRL: *n = (int) sizeof(sPgCtrl); return sPgCtrl;
        case PG_TV: *n = (int) sizeof(sPgTv); return sPgTv;
        case PG_GAMEPLAY: *n = (int) sizeof(sPgGameplay); return sPgGameplay;
        case PG_DISPLAY: *n = (int) sizeof(sPgDisplay); return sPgDisplay;
        case PG_PACKS: {
            int k;
            (void) psp_opt_texpacks(); /* (sets sCount[OPT_TEXPACK]: "Off" + the packs found) */
            *n = (sCount[OPT_TEXPACK] < PACK_ROWS) ? sCount[OPT_TEXPACK] : PACK_ROWS;
            for (k = 0; k < *n; k++) {
                sPgPacks[k] = (u8) (ROW_PACK0 + k);
            }
            return sPgPacks;
        }
        case PG_NET:
            if (sFsMode) {
                *n = (int) sizeof(sPgNetFs);
                return sPgNetFs;
            }
            *n = (int) sizeof(sPgNet);
            return sPgNet;
#if PSP_NETPLAY
        case PG_RULES: *n = (int) sizeof(sPgRules); return sPgRules;
        case PG_HOST: *n = (int) sizeof(sPgHost); return sPgHost;
        case PG_ROOMS: {
            int k;
            for (k = 0; k < sFsRoomCount && k < PSP_NP_MAX_ROOMS; k++) {
                sPgRooms[k] = (u8) (ROW_ROOM0 + k);
            }
            sPgRooms[k] = ROW_ROOMSEARCH;
            *n = k + 1;
            return sPgRooms;
        }
#endif
        default:
            if (sFsMode) {
                *n = (int) sizeof(sPgMainFs);
                return sPgMainFs;
            }
            if (psp_netplay_in_room()) {
                *n = (int) sizeof(sPgMain);
                return sPgMain;
            }
            *n = (int) sizeof(sPgMainSolo);
            return sPgMainSolo;
    }
}

/* Sections: the pages of the section a page belongs to (NULL: the main list and the Room Rules page) and the main list's row that enters it
 * (B goes back to it). */
static const u8 *psp_opt_section(int page, int *n, int *entry) {
    const u8 *sec = NULL;
    int cnt = 0, ent = -1;
    switch (page) {
        case PG_AUDIO: case PG_TV: sec = sSecSys; cnt = (int) sizeof(sSecSys); ent = ROW_SECSYS; break;
        case PG_VIDEO: case PG_GAMEPLAY: case PG_DISPLAY: case PG_PACKS: sec = sSecGame; cnt = (int) sizeof(sSecGame); ent = ROW_SECGAME; break;
        case PG_CTRL: sec = sSecCtrl; cnt = (int) sizeof(sSecCtrl); ent = ROW_CONTROLS; break;
        case PG_NET: sec = sSecNet; cnt = (int) sizeof(sSecNet); ent = ROW_NETPAGE; break;
        default: break;
    }
    if (n != NULL) *n = cnt;
    if (entry != NULL) *entry = ent;
    return sec;
}
static int psp_opt_page_entry(int page) {
    int ent;
    (void) psp_opt_section(page, NULL, &ent);
    return ent;
}
/* where the page is in its section (-1: not in one) */
static int psp_opt_tab_index(int page) {
    int n, i;
    const u8 *sec = psp_opt_section(page, &n, NULL);
    for (i = 0; sec != NULL && i < n; i++) {
        if (sec[i] == page) {
            return i;
        }
    }
    return -1;
}
/* pages in the current page's section (1: L / R have nowhere to go) */
static int psp_opt_tab_count(void) {
    int n;
    return psp_opt_section(sPage, &n, NULL) != NULL ? n : 0;
}
/* the previous / next page of the section, -1 at its first / last page (no wrap-around) */
static int psp_opt_tab_step(int dir) {
    int n;
    const u8 *sec = psp_opt_section(sPage, &n, NULL);
    const int i = psp_opt_tab_index(sPage) + dir;
    return (sec != NULL && i >= 0 && i < n) ? sec[i] : -1;
}

/* The description box under a page (as SM64 Plus): what the row under the cursor does, in a line or two. */
static const char *const sTrDescReset[LANG_COUNT] = TR("Puts this page back to its defaults.", "Remet cette page à ses valeurs par défaut.",
                                                       "Setzt diese Seite auf die Standardwerte zurück.", "コノ ページヲ ショキチニ モドス");
static const char *const sTrDescBind[LANG_COUNT] = TR("The PSP button for this N64 button. Press " GA ", then the new button.",
                                                      "Le bouton PSP de ce bouton N64. " GA ", puis le nouveau bouton.",
                                                      "Die PSP-Taste für diese N64-Taste. " GA ", dann die neue Taste.",
                                                      GA "ヲ オシテカラ アタラシイ ボタンヲ オス");
static const char *const sTrDescPack[LANG_COUNT] = TR(GA ": use this pack. Packs go in the texpacks folder, next to EBOOT.PBP.",
                                                      GA " : utiliser ce pack. Les packs vont dans le dossier texpacks, à côté de l'EBOOT.",
                                                      GA ": dieses Paket nutzen. Pakete kommen in den Ordner texpacks neben der EBOOT.",
                                                      GA " デ コノ パックヲ ツカウ");
static const char *const sTrDescRule[LANG_COUNT] = TR("Chosen by the host when the room was made.", "Choisi par l'hôte en créant la partie.",
                                                      "Vom Host beim Erstellen des Raums gewählt.", "ホストガ ヘヤヲ ツクルトキニ キメタ");
static const char *const sTrDescRoom[LANG_COUNT] = TR(GA ": join this room. You play on the host's save file.",
                                                      GA " : rejoindre. Tu joues sur la sauvegarde de l'hôte.",
                                                      GA ": beitreten. Gespielt wird mit dem Spielstand des Hosts.", GA " デ サンカ");
#if PSP_NETPLAY
/* Host a Game: what each rule does (its own words; sm64coopdx has the same settings) */
static const char *const sTrDescHs[PSP_NP_SET_COUNT][LANG_COUNT] = {
    TR("Shows each player's name over their head.", "Affiche le pseudo au-dessus de chaque joueur.", "Zeigt den Namen über jedem Spieler.",
       "プレイヤーノ ナマエヲ ヒョウジ"),
    TR("Whether players pass through, push each other, or can hurt each other.", "Les joueurs se traversent, se poussent ou se blessent.",
       "Spieler gehen durch, schubsen oder verletzen sich.", "プレイヤードウシノ セッショク"),
    TR("How far players knock each other back.", "La distance du recul entre joueurs.", "Wie weit Spieler sich zurückstoßen.", "フットブ キョリ"),
    TR("What both players do when one of them gets a star.", "Ce qui se passe quand un joueur prend une étoile.",
       "Was passiert, wenn einer einen Stern holt.", "スターヲ トッタアト"),
    TR("A player who dies floats in a bubble until the other one frees them.", "Un joueur mort flotte dans une bulle jusqu'à ce que l'autre le libère.",
       "Wer stirbt, schwebt in einer Blase, bis der andere ihn befreit.", "ヤラレタラ バブルデ マツ"),
    TR("New files start without the opening and without Bowser's message at the castle door.",
       "Les nouveaux fichiers commencent sans l'intro ni le message de Bowser à la porte du château.",
       "Neue Dateien starten ohne Intro und ohne Bowsers Nachricht an der Schlosstür.", "オープニングト クッパノ メッセージヲ トバス"),
    TR("START also pauses at doors, in fade-ins and in scenes like a star dance.",
       "START met aussi en pause aux portes, pendant les fondus et les scènes comme la danse de l'étoile.",
       "START pausiert auch an Türen, bei Einblendungen und in Szenen wie dem Sternentanz.", "ドアヤ デモノ トチュウデモ ポーズ デキル"),
    TR("Each character moves a bit differently: Luigi jumps higher, the Toads are faster, Wario is heavier.",
       "Chaque perso bouge un peu différemment : Luigi saute plus haut, les Toad sont plus rapides, Wario est plus lourd.",
       "Jede Figur bewegt sich etwas anders: Luigi springt höher, die Toads sind schneller, Wario ist schwerer.",
       "キャラゴトニ ウゴキガ スコシ チガウ"),
};
#endif
static const char *const sTrDescVol[LANG_COUNT] = TR("100 is the game's original loudness.", "100 = le volume d'origine du jeu.",
                                                     "100 = Originallautstärke des Spiels.", "100ガ オリジナルノ オオキサ");
static const struct { u8 row; const char *t[LANG_COUNT]; } sDesc[] = {
    { OPT_FPSCAP, TR("60 is smoother. 30 leaves the console more room in busy places. Online it is always 30.",
                     "60 est plus fluide. 30 laisse plus de marge dans les endroits chargés. En ligne, toujours 30.",
                     "60 ist flüssiger. 30 lässt der Konsole an vollen Stellen mehr Luft. Online immer 30.",
                     "60 ハ ナメラカ  30 ハ オモイ バショデ ヨユウガ アル  オンラインデハ 30") },
    { OPT_PACING, TR("Keep FPS: always aims for the limit (if it can't, the game slows down). Keep Speed: lowers the FPS instead.",
                     "Garder les FPS : vise toujours la limite (sinon le jeu ralentit). Garder la vitesse : baisse plutôt les FPS.",
                     "FPS halten: zielt immer aufs Limit (sonst wird das Spiel langsamer). Tempo halten: senkt lieber die FPS.",
                     "FPSユウセン ハ ゲンカイヲ メザス  スピードユウセン ハ FPSヲ サゲテ ソクドヲ タモツ") },
    { OPT_OBJDIST, TR("How far away enemies and objects keep moving and being drawn. 100% is the original.",
                      "Distance à laquelle ennemis et objets restent actifs et visibles. 100% = l'original.",
                      "Wie weit entfernt Gegner und Objekte aktiv und sichtbar bleiben. 100% = Original.",
                      "テキヤ オブジェクトガ ウゴキ ミエル キョリ  100%ガ オリジナル") },
    { OPT_FARDIST, TR("How far the scenery is drawn. 100% is the original.", "Jusqu'où le décor est affiché. 100% = l'original.",
                      "Wie weit die Landschaft gezeichnet wird. 100% = Original.", "ケシキガ ミエル キョリ  100%ガ オリジナル") },
    { OPT_CULLOBJ, TR("Vertical also skips objects above or below the view (faster). Original only skips them at the sides.",
                      "Vertical ignore aussi les objets au-dessus ou en dessous de la vue (plus rapide). Original : seulement sur les côtés.",
                      "Vertikal lässt auch Objekte über oder unter dem Bild weg (schneller). Original: nur seitlich.",
                      "スイチョク ハ ウエト シタノ ミエナイ モノモ カカナイ") },
    { OPT_SCREEN43, TR("4:3 shows the original N64 view with black bars at the sides. With the TV on, TV Aspect is used.",
                       "4:3 montre la vue N64 d'origine avec des bandes noires. Avec la TV, c'est Format TV qui compte.",
                       "4:3 zeigt das N64-Originalbild mit schwarzen Balken. Mit TV gilt das TV-Format.",
                       "4:3 ハ N64ノ ガメンデ リョウハシガ クロク ナル  TVデハ TVヒリツヲ ツカウ") },
    { OPT_CAMINVX, TR("C-Left and C-Right turn the camera the other way, and so does the stick in the C-Up view.",
                      "C-Gauche et C-Droite tournent la caméra dans l'autre sens, comme le stick en vue C-Haut.",
                      "C-Links und C-Rechts drehen die Kamera andersherum, ebenso der Stick in der C-Oben-Ansicht.",
                      "Cヒダリト Cミギデ カメラガ ギャクニ マワル") },
    { OPT_CAMINVY, TR("Up and down are swapped when you look around in the C-Up view.",
                      "Haut et bas sont inversés quand tu regardes autour en vue C-Haut.",
                      "Oben und unten sind vertauscht, wenn du dich in der C-Oben-Ansicht umsiehst.",
                      "Cウエノ シテンデ ウエト シタガ ギャクニ ナル") },
    { OPT_CAMCENTER, TR("Triangle puts the camera behind Mario. Not when the camera is fixed.",
                        "Triangle place la caméra derrière Mario. Pas quand la caméra est fixe.",
                        "Dreieck stellt die Kamera hinter Mario. Nicht bei fester Kamera.",
                        "サンカクデ カメラガ マリオノ ウシロニ マワル") },
    { OPT_CAMSMOOTH, TR("Holding C-Left or C-Right turns the camera smoothly instead of in steps.",
                        "Maintenir C-Gauche ou C-Droite tourne la caméra en douceur au lieu de par crans.",
                        "C-Links oder C-Rechts halten dreht die Kamera gleichmäßig statt in Stufen.",
                        "Cヒダリ Cミギヲ オシツヅケルト ナメラカニ マワル") },
    { OPT_STICKRESP, TR("Precise: Mario runs at full speed only with the stick pushed almost all the way, so small moves are easier.",
                        "Précis : Mario ne court à fond qu'avec le stick presque au bout, les petits pas sont plus faciles.",
                        "Präzise: Mario rennt erst mit fast ganz gedrücktem Stick voll, kleine Schritte gehen leichter.",
                        "セイミツ ハ スティックヲ タオシキルト ハシル") },
    { OPT_GP_HUD43, TR("Keeps the HUD (lives, coins, stars) in a 4:3 frame, as on the N64, instead of at the screen edges.",
                       "Garde le HUD (vies, pièces, étoiles) dans un cadre 4:3 comme sur N64, au lieu des bords de l'écran.",
                       "Hält das HUD (Leben, Münzen, Sterne) in einem 4:3-Rahmen wie auf dem N64 statt am Bildrand.",
                       "HUDヲ N64ノヨウニ ガメンノ ウチガワニ ヒョウジ") },
    { OPT_GP_HPBAR, TR("The health meter stays on screen even when it is full.", "La jauge d'énergie reste à l'écran même pleine.",
                       "Die Energieanzeige bleibt auch voll sichtbar.", "パワーメーターヲ イツモ ヒョウジ") },
    { OPT_GP_NOHUD, TR("Hides lives, coins, stars and health while you play.", "Cache vies, pièces, étoiles et énergie en jeu.",
                       "Blendet Leben, Münzen, Sterne und Energie im Spiel aus.", "プレイチュウ HUDヲ ケス") },
    { OPT_GP_FASTTEXT, TR("Message boxes open, turn their pages and close faster. The text is the same.",
                          "Les messages s'ouvrent, défilent et se ferment plus vite. Le texte ne change pas.",
                          "Textfenster öffnen, blättern und schließen schneller. Der Text bleibt gleich.",
                          "メッセージガ ハヤク ヒラキ ハヤク トジル") },
    { OPT_SHOWFPS, TR("Shows the frames per second in a corner of the screen.", "Affiche les images par seconde dans un coin de l'écran.",
                      "Zeigt die Bilder pro Sekunde in einer Bildecke an.", "FPSヲ ガメンノ スミニ ヒョウジ") },
    { ROW_TVPAGE, TR("The picture on a TV through the video cable (PSP-2000 / 3000). Opens with the cable plugged in.",
                     "L'image sur une TV avec le câble vidéo (PSP-2000 / 3000). S'ouvre avec le câble branché.",
                     "Das Bild über das Videokabel auf dem Fernseher (PSP-2000 / 3000). Geht mit eingestecktem Kabel auf.",
                     "ビデオケーブルデ TVニ ウツス (PSP-2000 / 3000)") },
    { OPT_TVOUT, TR("Off keeps the picture on the PSP. 480p needs a component cable. 240p and 480i also work with AV.",
                    "Non : image sur la PSP. 480p demande un câble composante, 240p et 480i marchent aussi en AV.",
                    "Aus: Bild auf der PSP. 480p braucht ein Komponentenkabel, 240p und 480i gehen auch mit AV.",
                    "オフデ PSPニ ヒョウジ  480pハ コンポーネントケーブル") },
    { OPT_TVASPECT, TR("16:9 fills a widescreen TV. 4:3 adds bars for an older TV.", "16:9 remplit une TV large. 4:3 ajoute des bandes pour une vieille TV.",
                       "16:9 füllt einen Breitbild-TV. 4:3 mit Balken für ältere Fernseher.", "ワイドTVナラ 16タイ9  フルイTVナラ 4タイ3") },
    { OPT_TVAREA, TR("Makes the picture narrower if your TV cuts off its sides.", "Rétrécit l'image en largeur si la TV coupe les côtés.",
                     "Macht das Bild schmaler, wenn der TV die Seiten abschneidet.", "TVデ ハシガ キレルナラ ヨコヲ チイサク") },
    { OPT_TVAREAY, TR("Makes the picture shorter if your TV cuts off the top or bottom.", "Rétrécit l'image en hauteur si la TV coupe le haut ou le bas.",
                      "Macht das Bild niedriger, wenn der TV oben oder unten abschneidet.", "TVデ ウエシタガ キレルナラ タテヲ チイサク") },
    { OPT_TVSHIFT, TR("Moves the picture up or down on the TV.", "Déplace l'image vers le haut ou le bas sur la TV.",
                      "Verschiebt das Bild auf dem TV nach oben oder unten.", "TVノ ガゾウヲ ウエカ シタニ ウゴカス") },
    { ROW_TVRESET, TR("Puts TV aspect, width, height and shift back to their defaults.", "Remet format, largeur, hauteur et décalage TV par défaut.",
                      "Setzt TV-Format, Breite, Höhe und Verschiebung zurück.", "TVノ セッテイヲ ショキチニ モドス") },
    { ROW_SOUNDMODE, TR("The same setting as on the file select screen.", "Le même réglage que sur l'écran de sélection.",
                        "Dieselbe Einstellung wie bei der Dateiauswahl.", "ファイルセレクトト オナジ セッテイ") },
    { OPT_SOUNDCPU, TR("Shows on the pause screen which processor makes the sound (CPU or Media Engine).",
                       "Affiche à la pause quel processeur fait le son (CPU ou Media Engine).",
                       "Zeigt in der Pause, welcher Prozessor den Ton macht (CPU oder Media Engine).", "ポーズデ オトヲ ツクル CPUヲ ヒョウジ") },
    { ROW_DEAD, TR("How far the stick must move before Mario does. Raise it if Mario moves by himself.",
                   "Distance avant que le stick ne réagisse. Augmente-la si Mario bouge tout seul.",
                   "Wie weit der Stick sich bewegen muss. Erhöhen, wenn Mario von selbst läuft.", "マリオガ カッテニ ウゴクナラ オオキク") },
    { OPT_GP_STAR, TR("After getting a star you stay in the level instead of going back to the castle. Not in Bowser's levels.",
                      "Après une étoile, tu restes dans le niveau au lieu de revenir au château. Pas chez Bowser.",
                      "Nach einem Stern bleibst du im Level, statt zum Schloss zurückzukehren. Nicht bei Bowser.",
                      "スターヲ トッテモ コースニ ノコル (クッパノ コースイガイ)") },
    { OPT_GP_PAUSE, TR("START also pauses while Mario goes through a door, in fade-ins and in scenes like a star dance.",
                       "START met aussi en pause quand Mario passe une porte, pendant les fondus et les scènes comme la danse de l'étoile.",
                       "START pausiert auch, wenn Mario durch eine Tür geht, bei Einblendungen und in Szenen wie dem Sternentanz.",
                       "ドアヤ スターノ ダンスノ トチュウデモ ポーズ デキル") },
    { OPT_GP_INTRO, TR("A new file starts without Peach's letter, Lakitu's opening and Bowser's message at the castle door.",
                       "Un nouveau fichier commence sans la lettre de Peach, l'intro de Lakitu ni le message de Bowser à la porte.",
                       "Eine neue Datei beginnt ohne Peachs Brief, Lakitus Intro und Bowsers Nachricht an der Tür.",
                       "アタラシイ ファイルデ オープニングト クッパノ メッセージヲ トバス") },
    { OPT_GP_EXIT, TR("Exit Course is on the pause screen at any moment, not only standing still.",
                      "Quitter le niveau est à la pause à tout moment, pas seulement à l'arrêt.",
                      "Level verlassen gibt es in der Pause jederzeit, nicht nur im Stand.", "イツデモ ポーズカラ コースヲ デラレル") },
    { OPT_GP_CAP, TR("Mario keeps his cap when an enemy or the wind would take it.", "Mario garde sa casquette quand un ennemi ou le vent la prendrait.",
                     "Mario behält seine Mütze, wenn ein Gegner oder der Wind sie nehmen würde.", "テキヤ カゼデ ボウシヲ ナクサナイ") },
    { OPT_GP_NOFALL, TR("Long falls don't hurt or stun Mario.", "Les grandes chutes ne blessent plus Mario.",
                        "Tiefe Stürze schaden Mario nicht.", "タカイトコロカラ オチテモ ダメージナシ") },
    { OPT_GP_LIVES, TR("Losing a life never lowers the count, so there is no Game Over.", "Perdre une vie ne baisse plus le compteur : pas de Game Over.",
                       "Leben gehen nie verloren, also kein Game Over.", "ザンキガ ヘラナイ") },
    { OPT_GP_BOUNCE, TR("Hold A when you land on an enemy to bounce higher. Not in rooms.",
                        "Maintiens A en sautant sur un ennemi pour rebondir plus haut. Pas en multijoueur.",
                        "Halte A beim Sprung auf einen Gegner, um höher zu springen. Nicht in Räumen.",
                        "テキヲ フムトキ Aヲ オスト タカク ハネル") },
    { OPT_GP_HANG, TR("Mario hangs from ceiling grates without holding A and moves faster. A or B lets go. Not in rooms.",
                      "Mario reste suspendu aux grilles sans tenir A et avance plus vite. A ou B pour lâcher. Pas en multijoueur.",
                      "Mario hängt ohne A zu halten an Deckengittern und hangelt schneller. A oder B lässt los. Nicht in Räumen.",
                      "Aヲ オサナクテモ ブラサガリ ハヤク ウゴク") },
    { OPT_GP_SWIM, TR("Holding A keeps Mario doing fast strokes instead of slowing to a kick. Not in rooms.",
                      "Tenir A fait nager Mario par brasses rapides au lieu de ralentir. Pas en multijoueur.",
                      "A halten lässt Mario schnell weiterschwimmen statt langsamer zu werden. Nicht in Räumen.",
                      "Aヲ オシツヅケルト ハヤク オヨギツヅケル") },
    { OPT_GP_SKIPACT, TR("A course starts at the first star you don't have yet. With all six, you pick as usual. Not in rooms.",
                         "Un niveau commence à la première étoile manquante. Avec les six, tu choisis comme d'habitude. Pas en multijoueur.",
                         "Ein Level startet beim ersten fehlenden Stern. Mit allen sechs wählst du wie gewohnt. Nicht in Räumen.",
                         "マダ トッテイナイ スターカラ ハジマル") },
    { OPT_GP_MOVESET, TR("Luigi jumps higher and can flutter, the Toads are faster, Wario is heavier. In rooms the host decides.",
                         "Luigi saute plus haut et plane un peu, les Toad sont plus rapides, Wario plus lourd. En multijoueur, l'hôte décide.",
                         "Luigi springt höher und flattert, die Toads sind schneller, Wario ist schwerer. In Räumen entscheidet der Host.",
                         "キャラゴトニ ウゴキガ スコシ チガウ") },
    { ROW_PACK0, TR("The game's own textures, with no pack.", "Les textures du jeu, sans pack.", "Die Originaltexturen, ohne Paket.", "パックヲ ツカワナイ") },
    { OPT_NETCHAR, TR("Who you play as in the room. Two players can't be the same character.",
                      "Ton personnage dans la partie. Deux joueurs ne peuvent pas avoir le même.",
                      "Deine Figur im Raum. Zwei Spieler können nicht dieselbe nehmen.", "ヘヤデ ツカウ キャラクター") },
    { ROW_NETRULES, TR("The rules the host chose for this room (read only).", "Les règles choisies par l'hôte (lecture seule).",
                       "Die Regeln, die der Host gewählt hat (nur lesen).", "ホストガ キメタ ルール") },
    { ROW_NETPAGE, TR("Host or join a room with a PSP nearby (Ad Hoc). The WLAN switch must be on.",
                      "Crée ou rejoins une partie avec une PSP proche (Ad Hoc). Le WLAN doit être activé.",
                      "Raum mit einer PSP in der Nähe (Ad Hoc). Der WLAN-Schalter muss an sein.", "チカクノ PSPト アソブ (WLANヲ オン)") },
    { ROW_NETHOST, TR("Pick the room's rules, then a file: the room opens with that file.",
                      "Choisis les règles, puis un fichier : la partie s'ouvre avec lui.",
                      "Regeln wählen, dann eine Datei: der Raum öffnet mit ihr.", "ルールト ファイルヲ エラブト ヘヤガ ヒラク") },
    { ROW_NETJOIN, TR("Lists the rooms nearby. You play on the host's save file.", "Liste les parties proches. Tu joues sur la sauvegarde de l'hôte.",
                      "Zeigt Räume in der Nähe. Gespielt wird mit dem Spielstand des Hosts.", "チカクノ ヘヤヲ サガス") },
    { ROW_HOSTOPEN, TR("Back to the files: the room opens when you pick one.", "Retour aux fichiers : la partie s'ouvre en choisissant un fichier.",
                       "Zurück zu den Dateien: der Raum öffnet, wenn du eine wählst.", "ファイルヲ エラブト ヘヤガ ヒラク") },
    { ROW_ROOMSEARCH, TR("Looks for rooms again.", "Cherche à nouveau des parties.", "Sucht erneut nach Räumen.", "モウイチド サガス") },
    { ROW_NETLEAVE, TR("Leaves the multiplayer room.", "Quitte la partie multijoueur.", "Verlässt den Mehrspieler-Raum.", "ヘヤヲ デル") },
};

static const char *psp_opt_desc(int row) {
    int i;
    if (row == OPT_RESET || row == ROW_GPRESET || row == ROW_AUDRESET || row == ROW_CTRLRESET || row == ROW_DISPRESET) return LT(sTrDescReset);
    if (row >= ROW_BIND0 && row < ROW_BIND0 + NUM_BINDS) return LT(sTrDescBind);
    if (row == ROW_MUSIC || row == ROW_SFX) return LT(sTrDescVol);
    if (IS_PACK_ROW(row) && row != ROW_PACK0) return LT(sTrDescPack);
    if (IS_ROOM_ROW(row)) return LT(sTrDescRoom);
#if PSP_NETPLAY
    if (IS_RULE_ROW(row)) return (sPage == PG_HOST) ? LT(sTrDescHs[row - ROW_RULE0]) : LT(sTrDescRule);
#endif
    for (i = 0; i < (int) (sizeof(sDesc) / sizeof(sDesc[0])); i++) {
        if (sDesc[i].row == row) {
            return LT(sDesc[i].t);
        }
    }
    return "";
}

static const char *const sTrLRPage[LANG_COUNT] = TR("L/R: Page", "L/R : Page", "L/R: Seite", "L/R ページ");

/* Menu layout: the main list is a short list of categories in a small box; each category is a page with a big title (< > at its sides:
 * L / R go to the previous / next page), a panel of "Label: Value" rows and a box at the bottom that says what the row under the
 * cursor does. The idea comes from SM64 Plus (by Mors); no code, text or graphics come from it, only the game's own text box and
 * fonts are used. Coordinates are the dialogs' (y from the bottom of the 320 x 240 screen). */
#define MAIN_BW 200    /* main list box: width (centered), top, row height */
#define MAIN_TOP 174
#define MAIN_RH 16
#define PANEL_TOP 178  /* page panel: top, row height (its width follows the screen, see psp_opt_layout) */
#define PANEL_RH 16
#define DESC_TOP 69    /* description box (as wide as the panel): top, height */
#define DESC_H 45
#define DESC_LH 13     /* description line height */
#define BAR_H 14       /* the gold cursor bar */
/* print_generic_string(x, y) draws the letters from about y + 3 to y + 14: a text at y sits centered on a BAR_H bar whose top is y + 15 */
#define TEXT_TO_BAR 15
static s16 sPanelX, sPanelW;
#define PANEL_X sPanelX
#define PANEL_W sPanelW
#define DESC_X sPanelX
#define DESC_W sPanelW
#define ROW_TEXT_MAXW (sPanelW - 56) /* wider "Label: Value" texts are squeezed sideways to this */

/* the panel uses most of the screen's width: up to 352 on the 16:9 screen, the 4:3 width minus a margin on a 4:3 TV picture */
static void psp_opt_layout(void) {
    s16 half = (s16) ((GFX_DIMENSIONS_FROM_RIGHT_EDGE(0) - GFX_DIMENSIONS_FROM_LEFT_EDGE(0)) / 2) - 6;
    if (half > 176) {
        half = 176;
    }
    sPanelX = 160 - half;
    sPanelW = 2 * half;
}

/* width of one converted character (see psp_opt_width) */
static s16 psp_opt_cw(u8 c) {
#if defined(VERSION_JP) || defined(VERSION_SH)
    if (c == 0xF0 || c == 0xF1) return 0;
    return (c == 0x9E) ? 5 : 10;
#else
    return gDialogCharWidths[c];
#endif
}

/* a converted text with its left edge at x, black shadow and an RGB color; sx < 1 squeezes it sideways */
static void psp_opt_print(s16 x, s16 y, u8 *buf, u8 r, u8 g, u8 b, f32 sx) {
    int k;
    for (k = 0; k < 2; k++) {
        const s16 px = x + (k ? 0 : 1), py = y - (k ? 0 : 1);
        if (k) {
            gDPSetEnvColor(gDisplayListHead++, r, g, b, sTextA);
        } else {
            gDPSetEnvColor(gDisplayListHead++, 0, 0, 0, sTextA);
        }
        if (sx > 0.999f) {
            print_generic_string(px, py, buf);
        } else {
            create_dl_translation_matrix(MENU_MTX_PUSH, px, py, 0.0f);
            create_dl_scale_matrix(MENU_MTX_NOPUSH, sx, 1.0f, 1.0f);
            print_generic_string(0, 0, buf);
            gSPPopMatrix(gDisplayListHead++, G_MTX_MODELVIEW);
        }
    }
}

/* the color of a value: Off / None red, On green, anything else light blue (grey on a row that can't be changed now) */
static void psp_opt_value_rgb(const char *v, int grey, u8 *c) {
    if (grey) {
        c[0] = c[1] = c[2] = 120;
    } else if (strcmp(v, LT(sTrOnOff[0])) == 0 || strcmp(v, LT(sTrNone)) == 0) {
        c[0] = 240; c[1] = 80; c[2] = 80;
    } else if (strcmp(v, LT(sTrOnOff[1])) == 0) {
        c[0] = 100; c[1] = 230; c[2] = 100;
    } else {
        c[0] = 110; c[1] = 210; c[2] = 255;
    }
}

/* breaks a converted text into lines of at most maxW pixels, at its spaces; returns how many lines it filled */
#define DESC_LINE_MAX 100
static int psp_opt_wrap(const u8 *src, u8 out[][DESC_LINE_MAX], int maxLines, s16 maxW) {
    int lines = 0, pos = 0;
    while (lines < maxLines) {
        int j, brk = -1, end, k;
        s16 w = 0;
        while (src[pos] == 0x9E) {
            pos++;
        }
        if (src[pos] == 0xFF) {
            break;
        }
        for (j = pos; src[j] != 0xFF && j - pos < DESC_LINE_MAX - 1; j++) {
            const s16 cw = psp_opt_cw(src[j]);
            if (w + cw > maxW) {
                break;
            }
            if (src[j] == 0x9E) {
                brk = j;
            }
            w += cw;
        }
        end = (src[j] == 0xFF || brk <= pos) ? j : brk;
        if (end > pos + 1 && (src[end - 1] == 0xF0 || src[end - 1] == 0xF1)) {
            end--; /* (a kana mark stays with its kana) */
        }
        for (k = pos; k < end; k++) {
            out[lines][k - pos] = src[k];
        }
        out[lines][end - pos] = 0xFF;
        lines++;
        pos = end;
    }
    return lines;
}

static f32 psp_opt_lerp(f32 v, f32 to, f32 k) {
    const f32 d = to - v;
    return (d > -0.02f && d < 0.02f) ? to : v + d * k;
}
static int psp_opt_round(f32 v) {
    return (int) (v + ((v >= 0.0f) ? 0.5f : -0.5f));
}
static f32 psp_opt_fadeout(f32 v) {
    return (v > 0.15f) ? v - 0.15f : 0.0f;
}

/* 60 fps: the menu is built once per game tick (30 Hz), so on its own it would move at 30 Hz. Like the HUD and the dialogs, it is drawn
 * at the midpoint between the last two ticks, and right before the tick's 2nd frame (pc_main.c patch_interpolations) the matrices of
 * the parts that move (the slide, the cursor bar, the scroll) and the title's letters are rewritten with the real state: it moves at
 * 60 Hz. In 30 fps mode the patch is applied before the only frame, so the real state is what is shown. */
enum { MP_SLIDE, MP_UNSLIDE, MP_BAR_MAIN, MP_BAR_PANEL, MP_SCROLL };
#define MP_MAX 8
static struct {
    Gfx *pos;
    u8 kind;
} sMp[MP_MAX];
static int sMpN, sMpMoving, sMpNv;
static Gfx *sMpTitle0, *sMpTitle1; /* the title's commands (screen-space texture rectangles) */
static int sMpTitleX, sMpTitleY;   /* the slide the title was drawn with */

static void psp_opt_mp_xy(int kind, f32 *x, f32 *y) {
    f32 rel;
    switch (kind) {
        case MP_SLIDE: *x = sAnimX; *y = sAnimY; break;
        case MP_UNSLIDE: *x = -sAnimX; *y = -sAnimY; break;
        case MP_BAR_MAIN: *x = (f32) (160 - MAIN_BW / 2 + 5); *y = (f32) (MAIN_TOP - 5) - (f32) MAIN_RH * sBarF; break;
        case MP_BAR_PANEL:
            rel = sBarF - sScrollF;
            rel = (rel < 0.0f) ? 0.0f : ((rel > (f32) (sMpNv - 1)) ? (f32) (sMpNv - 1) : rel);
            *x = (f32) (PANEL_X + 5);
            *y = (f32) (PANEL_TOP - 5) - (f32) PANEL_RH * rel;
            break;
        default: *x = 0.0f; *y = (f32) PANEL_RH * sScrollF; break; /* MP_SCROLL */
    }
}

/* a translation (pushed) that follows one of the animations, and is patched for the 2nd frame */
static void psp_opt_mp_push(int kind) {
    Gfx *pos = gDisplayListHead;
    f32 x, y;
    psp_opt_mp_xy(kind, &x, &y);
    create_dl_translation_matrix(MENU_MTX_PUSH, x, y, 0.0f);
    if (gDisplayListHead != pos && sMpN < MP_MAX) {
        sMp[sMpN].pos = pos;
        sMp[sMpN].kind = (u8) kind;
        sMpN++;
    }
}

/* the cursor bar: a box whose translation follows the bar's glide */
static void psp_opt_bar_box(int kind, s16 w, s16 h, u8 a) {
    psp_opt_mp_push(kind);
    create_dl_scale_matrix(MENU_MTX_NOPUSH, w / 130.0f, h / 80.0f, 1.0f);
    gDPSetEnvColor(gDisplayListHead++, 150, 115, 0, (u8) ((u32) a * sTextA / 255));
    gSPDisplayList(gDisplayListHead++, dl_draw_text_bg_box);
    gSPPopMatrix(gDisplayListHead++, G_MTX_MODELVIEW);
}

int psp_opt_patch_pending(void) {
    return sMpMoving && (sMpN > 0 || sMpTitle0 != NULL);
}

void psp_opt_patch_interpolated(void) {
    int k;
    for (k = 0; k < sMpN; k++) {
        Mtx *mtx = alloc_display_list(sizeof(Mtx));
        f32 x, y;
        if (mtx == NULL) {
            break;
        }
        psp_opt_mp_xy(sMp[k].kind, &x, &y);
        guTranslate(mtx, x, y, 0.0f);
        gSPMatrix(sMp[k].pos, VIRTUAL_TO_PHYSICAL(mtx), G_MTX_MODELVIEW | G_MTX_MUL | G_MTX_PUSH);
    }
    if (sMpTitle0 != NULL) {
        /* the title's letters are rectangles in screen coordinates (10.2 fixed point): they are moved by hand */
        const int dx = psp_opt_round((sAnimX - (f32) sMpTitleX) * 4.0f), dy = -psp_opt_round((sAnimY - (f32) sMpTitleY) * 4.0f);
        Gfx *g;
        for (g = sMpTitle0; g < sMpTitle1 && (dx != 0 || dy != 0); g++) {
            if ((u8) (g->words.w0 >> 24) != G_TEXRECT || g + 2 >= sMpTitle1) {
                continue;
            }
#ifdef F3DEX_GBI_2E
            g[0].words.w0 = (g[0].words.w0 & 0xFF000000u) | (((u32) ((s32) (g[0].words.w0 << 8) >> 8) + (u32) dx) & 0xFFFFFFu);
            g[0].words.w1 = (g[0].words.w1 & 0xFF000000u) | (((u32) ((s32) (g[0].words.w1 << 8) >> 8) + (u32) dy) & 0xFFFFFFu);
            g[1].words.w0 = (g[1].words.w0 & 0xFF000000u) | (((u32) ((s32) (g[1].words.w0 << 8) >> 8) + (u32) dx) & 0xFFFFFFu);
            g[1].words.w1 = (g[1].words.w1 & 0xFF000000u) | (((u32) ((s32) (g[1].words.w1 << 8) >> 8) + (u32) dy) & 0xFFFFFFu);
#else
            g[0].words.w0 = (g[0].words.w0 & 0xFF000000u) | ((((g[0].words.w0 >> 12) + dx) & 0xFFFu) << 12) | (((g[0].words.w0) + dy) & 0xFFFu);
            g[0].words.w1 = (g[0].words.w1 & 0xFF000000u) | ((((g[0].words.w1 >> 12) + dx) & 0xFFFu) << 12) | (((g[0].words.w1) + dy) & 0xFFFu);
#endif
            g += 2; /* (the rectangle takes 3 commands) */
        }
    }
    sMpN = 0;
    sMpTitle0 = sMpTitle1 = NULL;
}

static void psp_opt_draw_now(void) {
    u8 title[48], lab[96], val[64], sep[8], dl[3][DESC_LINE_MAX];
    const u8 *rows;
    int n, i, nv, ndl = 0;
    char status[96];
    int stCol = 0;
    int isMain, tab, ntab, tabi, ax, ay, tshk;
    u8 baseA;
    f32 bob;

    rows = psp_opt_page_rows(&n);
    isMain = (sPage == PG_MAIN);
    ntab = psp_opt_tab_count();
    tabi = psp_opt_tab_index(sPage);
    tab = (ntab > 1); /* (a section with one page has no < > and no "L/R: Page") */
    nv = isMain ? n : ((n < PAGE_VIS) ? n : PAGE_VIS);
    sMpNv = nv;
    psp_opt_layout();
    shade_screen();

    ax = psp_opt_round(sAnimX);
    ay = psp_opt_round(sAnimY);
    {
        /* a page that slides in fades in too (the menu opening does not: it slides in whole, from below the screen) */
        const f32 fx = (sAnimX < 0.0f ? -sAnimX : sAnimX) / ANIM_SLIDE_TAB;
        const f32 fy = (sAnimY < 0.0f ? -sAnimY : sAnimY) / ANIM_SLIDE_SEC;
        f32 f = !sAnimFade ? 0.0f : ((fx > fy) ? fx : fy);
        f = (f > 1.0f) ? 0.0f : 1.0f - f;
        baseA = (u8) (255.0f * f);
    }
    tshk = psp_opt_round(sinf((f32) sAnimT * 2.4f) * sTitleShake * 5.0f);

    if (sPage == PG_TV && sVal[OPT_TVOUT] > 0 && !psp_opt_tv_locked()) {
        /* white frame at the edge of the image: shows how far the image reaches on your TV (if any side is not visible, lower the width / height) */
        /* from edge to edge of the REAL image: in 16:9 it is wider than the classic screen's 320 (like the HUD, which sticks to the edges) */
        const int bl = GFX_DIMENSIONS_RECT_FROM_LEFT_EDGE(0), br = GFX_DIMENSIONS_RECT_FROM_RIGHT_EDGE(0);
        psp_opt_box(bl, 240, br - bl, 2, 255, 255, 255, 255);
        psp_opt_box(bl, 2, br - bl, 2, 255, 255, 255, 255);
        psp_opt_box(bl, 240, 2, 240, 255, 255, 255, 255);
        psp_opt_box(br - 2, 240, 2, 240, 255, 255, 255, 255);
    }

    /* everything below moves with the slide (the corner texts are put back in place) */
    psp_opt_mp_push(MP_SLIDE);
    sTextA = baseA;

    /* big title: HUD color letters (12 px per letter); in Japanese the HUD font has no kana, so it goes with the dialog font at 1.8x */
    psp_opt_str(title, LT(sTrTitle[sPage]), sizeof(title));
    if (psp_opt_lang() == LANG_JP) {
        const f32 sc = 1.8f;
        const s16 tx = 160 - (s16) ((f32) psp_opt_width(title) * sc * 0.5f) + tshk;
        int k;
        gSPDisplayList(gDisplayListHead++, dl_ia_text_begin);
        for (k = 0; k < 2; k++) {
            gDPSetEnvColor(gDisplayListHead++, k ? 255 : 0, k ? 255 : 0, k ? 255 : 0, baseA);
            create_dl_translation_matrix(MENU_MTX_PUSH, tx + (k ? 0 : 1), 174 + (k ? 0 : -1), 0.0f);
            create_dl_scale_matrix(MENU_MTX_NOPUSH, sc, sc, 1.0f);
            print_generic_string(0, 0, title);
            gSPPopMatrix(gDisplayListHead++, G_MTX_MODELVIEW);
        }
        gSPDisplayList(gDisplayListHead++, dl_ia_text_end);
    } else {
        /* (the HUD letters are drawn in screen coordinates: the slide is added by hand) */
        gSPDisplayList(gDisplayListHead++, dl_rgba16_text_begin);
        gDPSetEnvColor(gDisplayListHead++, 255, 255, 255, baseA);
        sMpTitle0 = gDisplayListHead;
        print_hud_lut_string(HUD_LUT_GLOBAL, 160 - (int) strlen(LT(sTrTitle[sPage])) * 6 + ax + tshk, 40 - ay, title);
        sMpTitle1 = gDisplayListHead;
        sMpTitleX = ax;
        sMpTitleY = ay;
        gSPDisplayList(gDisplayListHead++, dl_rgba16_text_end);
    }

    {
        if (--sNcPoll <= 0) {
            sNcPoll = 15;
            sNoCable = (psp_opt_tv_ready() && psp_dve_cable_state() == 0);
            sTvAcc = psp_opt_tv_access_now();
        }
    }

    /* the status of the moment (a TV mode on trial, the cable, the room, a button being captured): the first line of the description box */
    status[0] = '\0';
#if PSP_NETPLAY
    if (!sFsMode && sPage == PG_NET && psp_netplay_state() != PSP_NP_CONNECTED) {
        snprintf(status, sizeof(status), "%s", psp_netplay_status()); /* (waiting for a player / reconnecting) */
        stCol = 2;
    }
    if (sFsMode && (sPage == PG_NET || sPage == PG_HOST || sPage == PG_ROOMS)) {
        /* file select: what the network is doing (looking for rooms, joining one, a room up, an error), or the room about to be hosted */
        const int st = psp_netplay_state();
        if (sPage == PG_ROOMS && !sFsJoining && st != PSP_NP_ERROR) {
            if (sFsBusy) {
                snprintf(status, sizeof(status), "%s", LT(sTrFs[10]));
            } else if (sFsRoomCount == 0) {
                snprintf(status, sizeof(status), "%s", LT(sTrFs[7]));
            }
        } else if ((sPage == PG_ROOMS && sFsJoining) || psp_fs_in_room() || st == PSP_NP_ERROR) {
            snprintf(status, sizeof(status), "%.60s", psp_netplay_status());
        } else if (sFsHostPending && sPage == PG_NET) {
            snprintf(status, sizeof(status), "%s", LT(sTrFs[1]));
        }
        stCol = (st == PSP_NP_ERROR) ? 1 : 2;
    }
#endif
    if (sPage == PG_GAMEPLAY && !sFsMode && !psp_opt_room_rules()) {
        snprintf(status, sizeof(status), "%s", LT(sTrFs[14])); /* (the pause: the page is grey, it says where it is changed) */
        stCol = 2;
    }
    {
        const int left = gfx_scegu_tv_probation_left();
        if (left > 0) {
            snprintf(status, sizeof(status), LT(sTrTvKeep), sTvTxt[(sVal[OPT_TVOUT] > 0 && sVal[OPT_TVOUT] < 4) ? sVal[OPT_TVOUT] : 3], left);
            stCol = 1; /* 480p test: asks for confirmation */
        } else if (sPage == PG_TV && rows[sSel] == OPT_TVOUT && psp_opt_tv_ready()) {
            /* real cable state (queried every ~0.5 s); if unknown (no cable module), with the TV on A reconnects it by hand */
            static int sCabPoll = 0, sCab = -1;
            if (--sCabPoll <= 0) {
                sCabPoll = 15;
                sCab = psp_dve_cable_state();
            }
            if (sCab >= 0 && sCab <= 2) {
                const int hz = gfx_scegu_tv_vbl_hz10();
                if (hz > 0) {
                    snprintf(status, sizeof(status), "%s | %d.%dHz", LT(sTrCable[sCab]), hz / 10, hz % 10); /* (measured vblank Hz: for tuning the pacing) */
                } else {
                    snprintf(status, sizeof(status), "%s", LT(sTrCable[sCab]));
                }
            } else if (sVal[OPT_TVOUT] > 0) {
                snprintf(status, sizeof(status), "%s", LT(sTrTvHelp));
            }
        }
        if (sPage == PG_TV && sNoCable && psp_opt_tv_ready() && left == 0) {
            snprintf(status, sizeof(status), "%s", LT(sTrCable[0])); /* the whole page is grey: it says why on any of its rows (no cable) */
        }
    }
    if (sPage == PG_CTRL && rows[sSel] >= ROW_BIND0 && rows[sSel] < ROW_BIND0 + NUM_BINDS && sCapture >= 0) {
        snprintf(status, sizeof(status), "%s", LT(sTrWait));
        stCol = 1;
    }

    /* the description box's lines: the status first, then what the row under the cursor does */
    if (!isMain) {
        u8 db[192];
        if (status[0] != '\0') {
            psp_opt_str(dl[0], status, DESC_LINE_MAX);
            ndl = 1;
        }
        psp_opt_str(db, psp_opt_desc(rows[sSel]), sizeof(db));
        ndl += psp_opt_wrap(db, &dl[ndl], 3 - ndl, DESC_W - 32); /* (16 of margin on each side) */
    }

    /* boxes: the list / panel, the cursor bar (it glides to the row and pulses) and the description box */
    {
        const u8 barA = (u8) (205.0f + 25.0f * sinf((f32) sAnimT / 8.0f));
        if (isMain) {
            /* (5 of margin above the first bar and below the last one) */
            psp_opt_box(160 - MAIN_BW / 2, MAIN_TOP, MAIN_BW, MAIN_RH * (n - 1) + BAR_H + 10, 10, 20, 50, 190);
            psp_opt_bar_box(MP_BAR_MAIN, MAIN_BW - 10, BAR_H, barA);
        } else {
            psp_opt_box(PANEL_X, PANEL_TOP, PANEL_W, PANEL_RH * (nv - 1) + BAR_H + 10, 10, 20, 50, 190);
            psp_opt_bar_box(MP_BAR_PANEL, PANEL_W - 10, BAR_H, barA);
            if (ndl > 0) {
                psp_opt_box(DESC_X, DESC_TOP, DESC_W, DESC_H, 0, 0, 0, 170);
            }
        }
    }

    bob = sinf((f32) sAnimT / 8.0f);
    gSPDisplayList(gDisplayListHead++, dl_ia_text_begin);
#if !defined(VERSION_JP) && !defined(VERSION_SH)
    if (tab) {
        /* a section's page: < and > at the sides of the title, bobbing outwards, on the sides L and R can go to */
        u8 l[4], r[4];
        const int half = (int) strlen(LT(sTrTitle[sPage])) * 6;
        const int b = psp_opt_round((bob < 0.0f ? -bob : bob) * 4.0f);
        psp_opt_str(l, "<", sizeof(l));
        psp_opt_str(r, ">", sizeof(r));
        if (tabi > 0) {
            psp_opt_print(160 - half - 16 - b + tshk, 186, l, 255, 255, 255, 1.0f);
        }
        if (tabi < ntab - 1) {
            psp_opt_print(160 + half + 9 + b + tshk, 186, r, 255, 255, 255, 1.0f);
        }
    }
#endif
    if (isMain) {
        for (i = 0; i < n; i++) {
            const int y = MAIN_TOP - 5 - TEXT_TO_BAR - MAIN_RH * i;
            const int g = psp_opt_row_grey(rows[i]);
            const u8 c = g ? 120 : 255;
            const int shx = (i == sSel) ? psp_opt_round(sinf((f32) sAnimT * 2.4f) * sRowShake * 4.0f) : 0;
            psp_opt_str(lab, psp_opt_label(rows[i]), sizeof(lab));
            psp_opt_print(160 - psp_opt_width(lab) / 2 + shx, y, lab, c, c, (rows[i] == ROW_EXITTITLE && sExitConfirm > 0) ? 80 : c, 1.0f);
        }
    } else {
        /* the rows in view (while scrolling, the one leaving and the one coming in are drawn too, fading out at the panel's edges) */
        int i0 = (int) sScrollF - 1, i1 = (int) sScrollF + nv + 1;
        i0 = (i0 < 0) ? 0 : i0;
        i1 = (i1 > n) ? n : i1;
        psp_opt_str(sep, (psp_opt_lang() == LANG_JP) ? " " : ": ", sizeof(sep));
        psp_opt_mp_push(MP_SCROLL); /* (the rows are placed as if the list were not scrolled: this matrix scrolls them) */
        for (i = i0; i < i1; i++) {
            const int row = rows[i];
            const f32 rel = (f32) i - sScrollF;
            const int g = psp_opt_row_grey(row);
            const u8 lc = g ? 120 : 255;
            const int shx = (i == sSel) ? psp_opt_round(sinf((f32) sAnimT * 2.4f) * sRowShake * 4.0f) : 0;
            const int vy = (i == sSel) ? psp_opt_round(sValShake * 3.0f) : 0; /* a value that just changed hops */
            int y;
            f32 rf;
            s16 x0, tw;
            f32 sx = 1.0f;
            if (rel <= -0.5f || rel >= (f32) nv - 0.5f) {
                continue; /* (gone half a row past the panel's edge) */
            }
            rf = (rel < 0.0f) ? 1.0f + 2.0f * rel : ((rel > (f32) (nv - 1)) ? 1.0f - 2.0f * (rel - (f32) (nv - 1)) : 1.0f);
            sTextA = (u8) ((f32) baseA * rf);
            y = PANEL_TOP - 5 - TEXT_TO_BAR - PANEL_RH * i;
            if (IS_PACK_ROW(row)) {
                /* a pack: its name, and the one in use says so in green */
                const int inUse = (row - ROW_PACK0 == sVal[OPT_TEXPACK]);
                char iu[40];
                psp_opt_str(lab, (row == ROW_PACK0) ? LT(sTrPackOff) : psp_opt_texpacks()[row - ROW_PACK0], sizeof(lab));
                snprintf(iu, sizeof(iu), " (%s)", LT(sTrInUse));
                psp_opt_str(val, inUse ? iu : "", sizeof(val));
                tw = psp_opt_width(lab) + psp_opt_width(val);
                if (tw > ROW_TEXT_MAXW) {
                    sx = (f32) ROW_TEXT_MAXW / tw;
                }
                x0 = 160 - (s16) (tw * sx) / 2 + shx;
                psp_opt_print(x0, y, lab, lc, lc, lc, sx);
                psp_opt_print(x0 + (s16) (psp_opt_width(lab) * sx), y + vy, val, 100, 230, 100, sx);
            } else if (psp_opt_is_action(row)) {
                psp_opt_str(lab, psp_opt_label(row), sizeof(lab));
                tw = psp_opt_width(lab);
                if (tw > ROW_TEXT_MAXW) {
                    sx = (f32) ROW_TEXT_MAXW / tw;
                }
                psp_opt_print(160 - (s16) (tw * sx) / 2 + shx, y, lab, lc, lc, lc, sx);
            } else {
                const char *v = psp_opt_value_text(row);
                u8 vc[3];
                s16 wl, ws;
                psp_opt_value_rgb(v, g, vc);
                psp_opt_str(lab, psp_opt_label(row), sizeof(lab));
                psp_opt_str(val, v, sizeof(val));
                wl = psp_opt_width(lab);
                ws = psp_opt_width(sep);
                tw = wl + ws + psp_opt_width(val);
                if (tw > ROW_TEXT_MAXW) {
                    sx = (f32) ROW_TEXT_MAXW / tw;
                }
                x0 = 160 - (s16) (tw * sx) / 2 + shx;
                psp_opt_print(x0, y, lab, lc, lc, lc, sx);
                psp_opt_print(x0 + (s16) ((wl + ws) * sx), y + vy, val, vc[0], vc[1], vc[2], sx);
#if !defined(VERSION_JP) && !defined(VERSION_SH)
                if (i == sSel) {
                    /* arrows at the sides of the selected row: only the one on the side you can go to appears */
                    u8 l[4], r[4];
                    psp_opt_str(l, "<", sizeof(l));
                    psp_opt_str(r, ">", sizeof(r));
                    if (psp_opt_can_dec(row)) {
                        psp_opt_print(x0 - 12, y, l, 255, 255, 255, 1.0f);
                    }
                    if (psp_opt_can_inc(row)) {
                        psp_opt_print(x0 + (s16) (tw * sx) + 5, y, r, 255, 255, 255, 1.0f);
                    }
                }
#endif
            }
        }
        gSPPopMatrix(gDisplayListHead++, G_MTX_MODELVIEW);
        sTextA = baseA;
#if !defined(VERSION_JP) && !defined(VERSION_SH)
        /* up/down arrows at the right of the panel (bobbing): there are more rows in that direction */
        if (n > nv) {
            u8 up[2] = { 0x50, 0xFF };
            u8 dn[2] = { 0x51, 0xFF };
            const int b = psp_opt_round(bob * 2.0f);
            if (sScroll > 0) {
                psp_opt_print(PANEL_X + PANEL_W - 15, PANEL_TOP - 5 - TEXT_TO_BAR + b, up, 255, 255, 255, 1.0f);
            }
            if (sScroll < n - nv) {
                psp_opt_print(PANEL_X + PANEL_W - 15, PANEL_TOP - 5 - TEXT_TO_BAR - PANEL_RH * (nv - 1) - b, dn, 255, 255, 255, 1.0f);
            }
        }
#endif
        /* the lines centered in the box, up and down too (letters from y + 3 to y + 14) */
        const int y0 = DESC_TOP - DESC_H / 2 + (DESC_LH * (ndl - 1) + 11) / 2 - 14;
        for (i = 0; i < ndl; i++) {
            const int y = y0 - DESC_LH * i;
            const int isSt = (i == 0 && status[0] != '\0');
            psp_opt_print(160 - psp_opt_width(dl[i]) / 2, y, dl[i], isSt ? 255 : 215, isSt ? ((stCol == 1) ? 90 : 220) : 215,
                          isSt ? ((stCol == 1) ? 90 : 80) : 215, 1.0f);
        }
    }
    /* the corner texts stay where they are (the slide is taken off) */
    sTextA = 255;
    psp_opt_mp_push(MP_UNSLIDE);
    psp_opt_text(48, 9, LT(sTrBack), 0); /* bottom left corner */
    if (tab) {
        psp_opt_text(272, 9, LT(sTrLRPage), 0); /* bottom right corner */
    }
    gSPPopMatrix(gDisplayListHead++, G_MTX_MODELVIEW);
    sTextA = baseA;
    gSPDisplayList(gDisplayListHead++, dl_ia_text_end);
#if defined(VERSION_JP) || defined(VERSION_SH)
    /* the Japanese font has no arrows: they are drawn with stacked boxes (6 px triangles) */
    if (tab) {
        const int half = (int) ((f32) psp_opt_width(title) * 0.9f);
        const int b = psp_opt_round((bob < 0.0f ? -bob : bob) * 4.0f);
        if (tabi > 0) {
            psp_opt_tri(0, 160 - half - 14 - b + tshk, 193);
        }
        if (tabi < ntab - 1) {
            psp_opt_tri(1, 160 + half + 8 + b + tshk, 193);
        }
    }
    if (!isMain) {
        const int row = rows[sSel];
        const f32 rel = (f32) sSel - sScrollF;
        if (!psp_opt_is_action(row) && rel > -0.5f && rel < (f32) nv - 0.5f) {
            /* (measured again: the same width the row was drawn with) */
            const int y = PANEL_TOP - 5 - TEXT_TO_BAR - PANEL_RH * sSel; /* (scrolled by the matrix, like the rows) */
            const int shx = psp_opt_round(sinf((f32) sAnimT * 2.4f) * sRowShake * 4.0f);
            s16 tw;
            f32 sx = 1.0f;
            psp_opt_str(lab, psp_opt_label(row), sizeof(lab));
            psp_opt_str(val, psp_opt_value_text(row), sizeof(val));
            tw = psp_opt_width(lab) + psp_opt_width(sep) + psp_opt_width(val);
            if (tw > ROW_TEXT_MAXW) {
                sx = (f32) ROW_TEXT_MAXW / tw;
            }
            psp_opt_mp_push(MP_SCROLL);
            if (psp_opt_can_dec(row)) {
                psp_opt_tri(0, 160 - (s16) (tw * sx) / 2 - 11 + shx, y + 9);
            }
            if (psp_opt_can_inc(row)) {
                psp_opt_tri(1, 160 + (s16) (tw * sx) / 2 + 5 + shx, y + 9);
            }
            gSPPopMatrix(gDisplayListHead++, G_MTX_MODELVIEW);
        }
        if (n > nv) {
            const int b = psp_opt_round(bob * 2.0f);
            if (sScroll > 0) {
                psp_opt_tri(2, PANEL_X + PANEL_W - 14, PANEL_TOP - 12 + b);
            }
            if (sScroll < n - nv) {
                psp_opt_tri(3, PANEL_X + PANEL_W - 14, PANEL_TOP - 12 - PANEL_RH * (nv - 1) - b);
            }
        }
    }
#endif
    gSPPopMatrix(gDisplayListHead++, G_MTX_MODELVIEW);
    sTextA = 255;
}

/* one game tick of the menu: the animations take a step and the menu is drawn at the midpoint between the last tick and this one
 * (psp_opt_patch_interpolated() moves it to this tick's state for the 2nd frame) */
static void psp_opt_draw(void) {
    const f32 x0 = sAnimX, y0 = sAnimY, b0 = sBarF, s0 = sScrollF; /* (the last tick's state, or where a new slide starts) */
    f32 x1, y1, b1, s1;
    sAnimT++;
    sAnimX = x1 = psp_opt_lerp(sAnimX, 0.0f, 0.5f);
    sAnimY = y1 = psp_opt_lerp(sAnimY, 0.0f, 0.42f);
    sBarF = b1 = psp_opt_lerp(sBarF, (f32) sSel, 0.55f);
    sScrollF = s1 = psp_opt_lerp(sScrollF, (f32) sScroll, 0.55f);
    sValShake = psp_opt_fadeout(sValShake);
    sRowShake = psp_opt_fadeout(sRowShake);
    sTitleShake = psp_opt_fadeout(sTitleShake);
    sMpMoving = (x1 != x0 || y1 != y0 || b1 != b0 || s1 != s0);
    sAnimX = 0.5f * (x0 + x1);
    sAnimY = 0.5f * (y0 + y1);
    sBarF = 0.5f * (b0 + b1);
    sScrollF = 0.5f * (s0 + s1);
    sMpN = 0;
    sMpTitle0 = sMpTitle1 = NULL;
    psp_opt_draw_now();
    sAnimX = x1;
    sAnimY = y1;
    sBarF = b1;
    sScrollF = s1;
}

/* "SOUND: CPU / ME": which processor synthesizes the audio (the main CPU or the Media Engine). It is drawn on both pauses (castle and levels) only if
 * the "Show Sound CPU" option is on. */
void psp_options_sound_info(void) {
    if (sVal[OPT_SOUNDCPU]) {
        print_text(0, 0, "SOUND:");
        print_text(0 + (4 * 16), 0, psp_me_is_active() ? "ME" : "CPU");
    }
}

/* "R Options" in the corner of the pause screen, while the menu is closed (called after drawing the normal pause).
 * If the N64 R button was reassigned, it shows the physical button that opens it now. */
void psp_options_pause_prompt(void) {
    char name[48], txt[96];
    u8 buf[96];
    s16 x;

    if (sOpen) {
        return;
    }
    (void) name;
    snprintf(txt, sizeof(txt), GR ": %s", LT(sTrOptions)); /* (the game's R, whatever button it is on: like B: Return inside the menu) */
    if (psp_opt_lang() == LANG_EN) {
        x = 304 - (s16) strlen(txt) * 5; /* right-aligned, without going off the screen */
    } else {
        psp_opt_str(buf, txt, sizeof(buf));
        x = 296 - psp_opt_width(buf) / 2; /* same, but measuring the text (French, German, Japanese) */
    }
    if (x > 264) {
        x = 264;
    }
    gSPDisplayList(gDisplayListHead++, dl_ia_text_begin);
    psp_opt_text(x, 212, txt, 0);
    gSPDisplayList(gDisplayListHead++, dl_ia_text_end);
}

/* HOME with the TV active: the system HOME is blocked (the firmware dialog comes out deformed on the TV and leaving through it closes the console badly). So that it does not look
 * like the button is not responding: Lakitu's "the camera cannot move any further" buzz plays and for a few seconds a notice at the bottom center says the TV must be turned off to exit. */
extern int gfx_scegu_tv_is_on(void);
static const char *const sTrTvHome[LANG_COUNT] = TR("Turn TV Output Off to exit", "Désactivez la sortie TV pour quitter", "TV-Ausgabe ausschalten zum Beenden", "TVを オフニ シテクダサイ");
static unsigned int sHomePrev;
static unsigned long long sHomeUntil;

void psp_options_home_notice(void) {
    const unsigned int raw = gPspRawButtons;
    const unsigned int pressed = raw & ~sHomePrev;
    unsigned long long now = 0;

    sHomePrev = raw;
    if (!gfx_scegu_tv_is_on()) {
        sHomeUntil = 0;
        return;
    }
    if (sHomeUntil == 0 && !(pressed & PSP_CTRL_HOME)) {
        return; /* no active notice and no new HOME: there is no need to even read the clock */
    }
    sceRtcGetCurrentTick(&now);
    if (pressed & PSP_CTRL_HOME) {
        play_sound(SOUND_MENU_CAMERA_BUZZ, gDefaultSoundArgs);
        sHomeUntil = now + 3000000ULL; /* 3 s (the clock runs at 1 MHz) */
    }
    if (now >= sHomeUntil) {
        sHomeUntil = 0; /* already passed: the clock is no longer read until the next HOME */
    } else {
        create_dl_ortho_matrix();
        gDPSetScissor(gDisplayListHead++, G_SC_NON_INTERLACE, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
        gSPDisplayList(gDisplayListHead++, dl_ia_text_begin);
        psp_opt_text(160, 26, LT(sTrTvHome), 0);
        gSPDisplayList(gDisplayListHead++, dl_ia_text_end);
    }
}

#if PSP_NETPLAY
/* ---------------------------------------------------------------------------------------------------------------------------------------------
 * Multiplayer notices and name tag, after sm64coopdx (network_player.c: "<name> connected / entered <course>...", and nametags.c). They live
 * here because this file has the menu font, the UTF-8 conversion and the translations. Fed by pc/psp_netplay.c (game thread), drawn once per
 * frame at the end of the display list (psp_np_hud_draw, called by end_master_display_list).
 * ------------------------------------------------------------------------------------------------------------------------------------------ */
#include <math.h>
#include "area.h"
#include "camera.h"
#include "course_table.h"
#include "level_table.h"
#include "level_update.h"
#include "memory.h"
#ifdef VERSION_EU
#include "eu_translation.h"
#endif

enum { NPN_CONNECTED, NPN_DISCONNECTED, NPN_ENTERED_THIS, NPN_LEFT_THIS, NPN_ENTERED, NPN_COUNT };
static const char *const sTrNpNotice[NPN_COUNT][LANG_COUNT] = {
    TR("%s connected", "%s s'est connecté", "%s ist beigetreten", "%s ガ サンカシマシタ"),
    TR("%s disconnected", "%s s'est déconnecté", "%s hat das Spiel verlassen", "%s ガ タイシュツシマシタ"),
    TR("%s entered this level", "%s a rejoint ce niveau", "%s hat dieses Level betreten", "%s ガ コノコースニ キマシタ"),
    TR("%s left this level", "%s a quitté ce niveau", "%s hat dieses Level verlassen", "%s ガ コノコースを デマシタ"),
    TR("%s entered", "%s est entré dans", "%s betritt", "%s ガ イドウシマシタ"),
};
/* the castle has no course name: inside, grounds, courtyard */
static const char *const sTrNpCastle[3][LANG_COUNT] = {
    TR("Peach's Castle", "le château de Peach", "Peachs Schloss", "ピーチノ シロ"),
    TR("Castle Grounds", "les jardins du château", "den Schlossgarten", "シロノ ニワ"),
    TR("Castle Courtyard", "la cour du château", "den Schlosshof", "シロノ ナカニワ"),
};

/* The look is sm64coopdx's (djui_popup.c): a black box in the top right corner, light grey text centered in it with the player's name in
 * the player's colour, 6 seconds on screen fading out during the last one, the newest on top, and the same sound. */
#define NP_POPUP_MAX 3
#define NP_POPUP_TICKS 180 /* 6 seconds of game ticks */
#define NP_POPUP_FADE 30
#define NP_POPUP_SLIDE 5   /* ticks it takes to slide in from the top */
#define NP_LINE_MAX 64

struct NpPopup {
    u8 name[NP_LINE_MAX];    /* first line: the name (drawn in the player's colour; a notice of the game: its title)... */
    u8 line[2][NP_LINE_MAX]; /* ...followed by line[0]; line[1] is the second line (the course) */
    s16 nameWidth;
    s16 width[2];
    u8 lines;
    u8 rgb[3];
    u16 ticks; /* how long it stays */
    u32 born;  /* gGlobalTimer when it appeared */
};
extern s16 gMenuMode; /* ingame_menu.c: -1 = no pause menu */
static struct NpPopup sNpPopup[NP_POPUP_MAX];
static int sNpPopupCount;
static char sNpPeerName[PSP_NP_NAME_BYTES + 8];
static u8 sNpPeerTag[NP_LINE_MAX];
static s16 sNpPeerTagWidth;
static int sNpPeerCourse = -1; /* -1: not seen yet in this room */
static int sNpPeerLevel;
static int sNpPeerAct;

/* name tag interpolation (60 fps): the 1st frame of a tick is drawn halfway from the previous position, the 2nd at the real one */
static Mtx *sNpTagMtx;
static f32 sNpTagX, sNpTagY;
static u32 sNpTagTick;
static int sNpTagValid;

/* A player's text colour, as sm64coopdx does it (network_get_player_text_color): halfway between its cap's colour and white. The caps of
 * the characters' default palettes (sm64coopdx palettes/<character>.ini): Mario red, Luigi green, Toad red, Waluigi purple, Wario yellow. */
static void psp_np_player_colour(int character, u8 *rgb) {
    static const u8 sCap[PSP_CHAR_COUNT][3] = { { 0xFF, 0x00, 0x00 }, { 0x00, 0xFF, 0x00 }, { 0x10, 0x3C, 0xFF }, { 0xFF, 0xCD, 0x00 }, { 0x61, 0x26, 0xB0 }, { 0xFF, 0xBD, 0x00 } };
    int i;
    if (character < 0 || character >= PSP_CHAR_COUNT) {
        character = PSP_CHAR_MARIO;
    }
    for (i = 0; i < 3; i++) {
        rgb[i] = (u8) (127 + sCap[character][i] / 2);
    }
}

static void psp_np_popup_drop_old(void) {
    while (sNpPopupCount > 0 && (u32) (gGlobalTimer - sNpPopup[0].born) >= sNpPopup[0].ticks) {
        memmove(&sNpPopup[0], &sNpPopup[1], sizeof(sNpPopup[0]) * (NP_POPUP_MAX - 1));
        sNpPopupCount--;
    }
}

/* codes of a course name (the table of the pause menu, in the game's language; the first 3 characters are the course number) */
static void psp_np_course_name(u8 *dst, int course) {
    void **tbl;
    const u8 *name;
    int n = 0;
#ifdef VERSION_EU
    switch (eu_get_language()) {
        case LANGUAGE_FRENCH:
            tbl = segmented_to_virtual(course_name_table_eu_fr);
            break;
        case LANGUAGE_GERMAN:
            tbl = segmented_to_virtual(course_name_table_eu_de);
            break;
        default:
            tbl = segmented_to_virtual(course_name_table_eu_en);
            break;
    }
#else
    tbl = segmented_to_virtual(seg2_course_name_table);
#endif
    name = segmented_to_virtual(tbl[course - 1]);
    while (n < 3 && name[n] != 0xFF) {
        n++;
    }
    name += n;
    for (n = 0; n < NP_LINE_MAX - 1 && name[n] != 0xFF; n++) {
        dst[n] = name[n];
#if !defined(VERSION_JP) && !defined(VERSION_SH)
        /* "BOB-OMB BATTLEFIELD" -> "Bob-omb Battlefield", as sm64coopdx writes it (the Japanese font has no lower case) */
        if (n > 0 && dst[n] >= 0x0A && dst[n] <= 0x23 && dst[n - 1] != 0x9E && dst[n - 1] != 0xFF) {
            dst[n] += 0x1A;
        }
#endif
    }
    dst[n] = 0xFF;
}

static void psp_np_popup(int kind, int course, int level) {
    struct NpPopup *p;
    char txt[96];

    psp_np_popup_drop_old();
    if (sNpPopupCount >= NP_POPUP_MAX) {
        memmove(&sNpPopup[0], &sNpPopup[1], sizeof(sNpPopup[0]) * (NP_POPUP_MAX - 1));
        sNpPopupCount--;
    }
    p = &sNpPopup[sNpPopupCount++];
    /* every text starts with the name ("%s ..."): the name and the rest are kept apart, they have different colours */
    psp_opt_str(p->name, sNpPeerName, NP_LINE_MAX);
    p->nameWidth = psp_opt_width(p->name);
    snprintf(txt, sizeof(txt), "%s", LT(sTrNpNotice[kind]) + 2);
    psp_opt_str(p->line[0], txt, NP_LINE_MAX);
    p->width[0] = p->nameWidth + psp_opt_width(p->line[0]);
    p->lines = 1;
    psp_np_player_colour(sNpPeerChar, p->rgb);
    if (kind == NPN_ENTERED) {
        if (course >= COURSE_MIN && course < COURSE_CAKE_END) {
            psp_np_course_name(p->line[1], course);
        } else {
            const int which = (level == LEVEL_CASTLE_GROUNDS) ? 1 : ((level == LEVEL_CASTLE_COURTYARD) ? 2 : 0);
            psp_opt_str(p->line[1], LT(sTrNpCastle[which]), NP_LINE_MAX);
        }
        p->width[1] = psp_opt_width(p->line[1]);
        p->lines = 2;
    }
    p->born = gGlobalTimer;
    p->ticks = NP_POPUP_TICKS;
    play_sound(SOUND_MENU_PINCH_MARIO_FACE, gDefaultSoundArgs);
}

/* A notice of the game itself, like sm64coopdx's "\#ffa0a0\Disconnected:\#dcdcdc\ Server closed.": the title in its colour, the text under it in light grey.
 * It stays a little longer than a player's notice (it is often read on the way back to the file select). */
static void psp_np_popup_sys(const char *title, u8 r, u8 g, u8 b, const char *text) {
    struct NpPopup *p;

    psp_np_popup_drop_old();
    if (sNpPopupCount >= NP_POPUP_MAX) {
        memmove(&sNpPopup[0], &sNpPopup[1], sizeof(sNpPopup[0]) * (NP_POPUP_MAX - 1));
        sNpPopupCount--;
    }
    p = &sNpPopup[sNpPopupCount++];
    psp_opt_str(p->name, title, NP_LINE_MAX);
    p->nameWidth = psp_opt_width(p->name);
    p->line[0][0] = 0xFF;
    p->width[0] = p->nameWidth;
    p->lines = 1;
    if (text != NULL && text[0] != '\0') {
        psp_opt_str(p->line[1], text, NP_LINE_MAX);
        p->width[1] = psp_opt_width(p->line[1]);
        p->lines = 2;
    }
    p->rgb[0] = r;
    p->rgb[1] = g;
    p->rgb[2] = b;
    p->born = gGlobalTimer;
    p->ticks = NP_POPUP_TICKS + 60;
    play_sound(SOUND_MENU_PINCH_MARIO_FACE, gDefaultSoundArgs);
}

/* Why a room ended (PSP_NP_END_*), with sm64coopdx's wording where it has one (its lang files: SERVER_CLOSED). */
static const char *const sTrNpDisc[LANG_COUNT] = TR("Disconnected:", "Déconnecté :", "Verbindung getrennt:", "セツダンサレマシタ:");
static const char *const sTrNpEnd[5][LANG_COUNT] = {
    TR("", "", "", ""), /* (PSP_NP_END_LEFT: no notice) */
    TR("Server closed.", "Le serveur est fermé.", "Der Server wurde geschlossen.", "ルームガ トジラレマシタ"),
    TR("Connection lost.", "Connexion perdue.", "Verbindung verloren.", "ツウシンガ キレマシタ"),
    TR("The WLAN switch was turned off.", "Le WLAN a été désactivé.", "Der WLAN-Schalter ist aus.", "WLANスイッチガ オフニナリマシタ"),
    TR("Network error.", "Erreur réseau.", "Netzwerkfehler.", "ツウシンエラー"),
};
static const char *const sTrNpNoWlan[LANG_COUNT] = TR("This PSP has no WLAN.", "Cette PSP n'a pas de WLAN.", "Diese PSP hat kein WLAN.", "コノPSPニハ WLANガ アリマセン");
static const char *const sTrNpWlanOff[2][LANG_COUNT] = {
    TR("Multiplayer:", "Multijoueur :", "Mehrspieler:", "オンライン:"),
    TR("Turn the WLAN switch on.", "Active le WLAN.", "Schalte WLAN ein.", "WLANスイッチを オンニシテクダサイ"),
};

void psp_np_hud_room_ended(int reason) {
    if (reason <= PSP_NP_END_LEFT || reason > PSP_NP_END_ERROR) {
        return; /* (left by choice: nothing to say) */
    }
    psp_np_popup_sys(LT(sTrNpDisc), 0xFF, 0xA0, 0xA0, LT(sTrNpEnd[reason]));
}

void psp_np_hud_notice(int kind) {
    if (kind == PSP_NP_NOTE_WLAN_OFF) {
        psp_np_popup_sys(LT(sTrNpWlanOff[0]), 0xFF, 0xA0, 0xA0, LT(sTrNpWlanOff[1]));
    } else if (kind == PSP_NP_NOTE_NO_WLAN) {
        psp_np_popup_sys(LT(sTrNpWlanOff[0]), 0xFF, 0xA0, 0xA0, LT(sTrNpNoWlan));
    }
}

/* The other player's name: the console's nickname as far as the game's font can write it; without one (or with nothing writable), the
 * character it plays as. */
void psp_np_hud_peer_name(const char *utf8, int peerChar) {
    int i, any = 0;

    snprintf(sNpPeerName, sizeof(sNpPeerName), "%s", utf8 != NULL ? utf8 : "");
    psp_opt_str(sNpPeerTag, sNpPeerName, NP_LINE_MAX);
    for (i = 0; sNpPeerTag[i] != 0xFF; i++) {
        if (sNpPeerTag[i] != 0x9E) {
            any = 1;
        }
    }
    if (!any) {
        snprintf(sNpPeerName, sizeof(sNpPeerName), "%s", sCharTxt[(peerChar >= 0 && peerChar < PSP_CHAR_COUNT) ? peerChar : 0]);
        psp_opt_str(sNpPeerTag, sNpPeerName, NP_LINE_MAX);
    }
    sNpPeerTagWidth = psp_opt_width(sNpPeerTag);
    sNpPeerChar = peerChar;
}

/* up: 1 connected, 0 disconnected, -1 disconnected with no notice (the room itself ended: psp_np_hud_room_ended says so instead) */
void psp_np_hud_link(int up) {
    const int linked = up > 0;
    if (linked == sNpLinked) {
        return;
    }
    sNpLinked = linked;
    sNpPeerCourse = -1;
    sNpTagValid = 0;
    if (up >= 0) {
        psp_np_popup(up ? NPN_CONNECTED : NPN_DISCONNECTED, 0, 0);
    }
}

/* Where the other player is: a notice when it changes course (the same three cases as sm64coopdx). */
void psp_np_hud_peer_place(int known, int level, UNUSED int area, int act) {
    int course;

    sNpPeerKnown = known;
    if (!known || level < 1 || level >= LEVEL_COUNT) {
        return;
    }
    course = gLevelToCourseNumTable[level - 1];
    if (act == 99 || sNpPeerAct == 99 || gCurrCreditsEntry != NULL) {
        /* (sm64coopdx network_player_update_course_level: no "entered" notices for a player in the ending / the credits, nor when it comes out of them) */
    } else if (sNpPeerCourse >= 0 && course != sNpPeerCourse && course < COURSE_CAKE_END) {
        if (sNpPeerCourse == gCurrCourseNum && gCurrCourseNum != COURSE_NONE) {
            psp_np_popup(NPN_LEFT_THIS, 0, 0);
        } else if (course == gCurrCourseNum && gCurrCourseNum != COURSE_NONE) {
            psp_np_popup(NPN_ENTERED_THIS, 0, 0);
        } else {
            psp_np_popup(NPN_ENTERED, course, level);
        }
    }
    sNpPeerCourse = course;
    sNpPeerLevel = level;
    sNpPeerAct = act;
}

/* For the act selector (menu/star_select.c): the act the other player is playing if it is in that course right now, else 0. */
int psp_np_hud_peer_act(int course, int *peerChar) {
    if (!sNpLinked || !sNpPeerKnown || course == COURSE_NONE || sNpPeerCourse != course) {
        return 0;
    }
    if (peerChar != NULL) {
        *peerChar = sNpPeerChar;
    }
    return (sNpPeerAct == 99) ? 0 : sNpPeerAct; /* (the star it picked, see np_act; 99 = the credits) */
}

static void psp_np_codes(s16 x, s16 y, const u8 *codes, u8 r, u8 g, u8 b, u8 a) {
    gDPSetEnvColor(gDisplayListHead++, 0, 0, 0, a);
    print_generic_string(x + 1, y - 1, codes);
    gDPSetEnvColor(gDisplayListHead++, r, g, b, a);
    print_generic_string(x, y, codes);
}

#if PSP_NETPLAY_NAMETAGS
extern f32 gPspPerspFov; /* rendering_graph_node.c: vertical field of view of the last scene drawn */

/* The other player's name over its head: its position in front of the camera (what the renderer left in the object) projected to the
 * 320 x 240 space of the menus. Smaller with the distance, gone when far. Hidden while it crouches, crawls or is in a cannon, like in
 * sm64coopdx, and under the pause menu. */
static void psp_np_draw_tag(void) {
    struct Object *o = psp_np_game_remote();
    const struct MarioState *r = psp_np_game_remote_state();
    f32 cx, cy, depth, focal, x, y, scale, pitchSin, pitchCos, dx, dy, dz, len;
    f32 drawX, drawY;
    u8 alpha;
    Mtx *mtx, *scaleMtx;

    if (o == NULL || r == NULL || gMenuMode != -1 || gCurrentArea == NULL || gCurrentArea->camera == NULL || gPspPerspFov < 1.0f
        || !(o->header.gfx.node.flags & GRAPH_RENDER_ACTIVE) || (o->header.gfx.node.flags & GRAPH_RENDER_INVISIBLE)) {
        sNpTagValid = 0;
        return;
    }
    switch (r->action) {
        case ACT_START_CROUCHING:
        case ACT_CROUCHING:
        case ACT_STOP_CROUCHING:
        case ACT_START_CRAWLING:
        case ACT_CRAWLING:
        case ACT_STOP_CRAWLING:
        case ACT_IN_CANNON:
        case ACT_DISAPPEARED:
            sNpTagValid = 0;
            return;
    }

    /* the camera's pitch turns "175 units above the feet" into camera space */
    dx = gLakituState.focus[0] - gLakituState.pos[0];
    dy = gLakituState.focus[1] - gLakituState.pos[1];
    dz = gLakituState.focus[2] - gLakituState.pos[2];
    len = sqrtf(dx * dx + dy * dy + dz * dz);
    if (len < 1.0f) {
        sNpTagValid = 0;
        return;
    }
    pitchSin = dy / len;
    pitchCos = sqrtf(1.0f - pitchSin * pitchSin);
    cx = o->header.gfx.cameraToObject[0];
    cy = o->header.gfx.cameraToObject[1] + 175.0f * pitchCos;
    depth = -(o->header.gfx.cameraToObject[2] - 175.0f * pitchSin);
    if (depth < 150.0f || depth > 6000.0f) {
        sNpTagValid = 0;
        return;
    }
    focal = (SCREEN_HEIGHT / 2) / tanf(gPspPerspFov * 0.5f * 3.14159265f / 180.0f);
    x = SCREEN_WIDTH / 2 + cx / depth * focal;
    y = SCREEN_HEIGHT / 2 + cy / depth * focal;
    if (x < -60.0f || x > SCREEN_WIDTH + 60.0f || y < 0.0f || y > SCREEN_HEIGHT + 10.0f) {
        sNpTagValid = 0;
        return;
    }
    scale = 800.0f / depth;
    scale = scale > 1.0f ? 1.0f : (scale < 0.55f ? 0.55f : scale);
    alpha = (depth > 5000.0f) ? (u8) (255.0f * (6000.0f - depth) / 1000.0f) : 255;

    /* interpolated for the 1st frame of a 60 fps tick (psp_np_hud_patch puts the real position before the 2nd) */
    drawX = x;
    drawY = y;
    if (sNpTagValid && (u32) (gGlobalTimer - sNpTagTick) <= 1) {
        drawX = (sNpTagX + x) * 0.5f;
        drawY = (sNpTagY + y) * 0.5f;
    }
    sNpTagX = x;
    sNpTagY = y;
    sNpTagTick = gGlobalTimer;
    sNpTagValid = 1;

    mtx = (Mtx *) alloc_display_list(sizeof(Mtx));
    scaleMtx = (Mtx *) alloc_display_list(sizeof(Mtx));
    if (mtx == NULL || scaleMtx == NULL) {
        return;
    }
    guTranslate(mtx, drawX, drawY, 0.0f);
    guScale(scaleMtx, scale, scale, 1.0f);
    sNpTagMtx = mtx;
    gSPMatrix(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(mtx), G_MTX_MODELVIEW | G_MTX_MUL | G_MTX_PUSH);
    gSPMatrix(gDisplayListHead++, VIRTUAL_TO_PHYSICAL(scaleMtx), G_MTX_MODELVIEW | G_MTX_MUL | G_MTX_NOPUSH);
    gSPDisplayList(gDisplayListHead++, dl_ia_text_begin);
    {
        /* the player's colour with a dark outline of the same colour, like sm64coopdx's name tags */
        static const s8 sOutline[4][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
        u8 rgb[3];
        int k;
        psp_np_player_colour(sNpPeerChar, rgb);
        gDPSetEnvColor(gDisplayListHead++, rgb[0] / 4, rgb[1] / 4, rgb[2] / 4, alpha);
        for (k = 0; k < 4; k++) {
            print_generic_string(-sNpPeerTagWidth / 2 + sOutline[k][0], sOutline[k][1], sNpPeerTag);
        }
        gDPSetEnvColor(gDisplayListHead++, rgb[0], rgb[1], rgb[2], alpha);
        print_generic_string(-sNpPeerTagWidth / 2, 0, sNpPeerTag);
    }
    gSPDisplayList(gDisplayListHead++, dl_ia_text_end);
    gSPPopMatrix(gDisplayListHead++, G_MTX_MODELVIEW);
}
#endif

/* Called with the other interpolation patches (pc_main.c), between the two frames of a 60 fps tick: the name tag goes to its real place. */
void psp_np_hud_patch(void) {
    if (sNpTagMtx != NULL) {
        guTranslate(sNpTagMtx, sNpTagX, sNpTagY, 0.0f);
        sNpTagMtx = NULL;
    }
}

void psp_np_hud_draw(void) {
    int i;
    s16 top;

    sNpTagMtx = NULL;
    psp_np_popup_drop_old();
    if (sNpPopupCount == 0 && !sNpLinked) {
        return;
    }
    create_dl_ortho_matrix();
    gDPSetScissor(gDisplayListHead++, G_SC_NON_INTERLACE, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
#if PSP_NETPLAY_NAMETAGS
    if (sNpLinked && psp_np_room_setting(PSP_NP_SET_NAMETAGS)) { /* (the room's Nametags rule) */
        psp_np_draw_tag();
    }
#endif
    /* notices: stacked from the very top right corner (over the HUD, like sm64coopdx), the newest on top */
    top = 239;
    for (i = sNpPopupCount - 1; i >= 0; i--) {
        const struct NpPopup *p = &sNpPopup[i];
        const u32 age = gGlobalTimer - p->born;
        const f32 fade = (age > (u32) p->ticks - NP_POPUP_FADE) ? (f32) ((u32) p->ticks - age) / NP_POPUP_FADE : 1.0f;
        const u8 alpha = (u8) (255.0f * fade * fade);
        const s16 textW = (p->lines == 2 && p->width[1] > p->width[0]) ? p->width[1] : p->width[0];
        const s16 w = (textW + 16 > 130) ? textW + 16 : 130;
        const s16 h = (s16) (p->lines * 14 + 8);
        const s16 x = (s16) GFX_DIMENSIONS_FROM_RIGHT_EDGE(1) - w; /* the real right edge of the wide screen */
        const s16 cx = x + w / 2;
        s16 y = top;
        s16 tx;

        if (age < NP_POPUP_SLIDE) {
            y += (s16) ((NP_POPUP_SLIDE - age) * h / NP_POPUP_SLIDE); /* slides in from above */
        }
        psp_opt_box(x, y, w, h, 0, 0, 0, (u8) (alpha * 220 / 255));
        gSPDisplayList(gDisplayListHead++, dl_ia_text_begin);
        tx = cx - p->width[0] / 2;
        psp_np_codes(tx, y - 16, p->name, p->rgb[0], p->rgb[1], p->rgb[2], alpha);
        psp_np_codes(tx + p->nameWidth, y - 16, p->line[0], 220, 220, 220, alpha);
        if (p->lines == 2) {
            psp_np_codes(cx - p->width[1] / 2, y - 30, p->line[1], 220, 220, 220, alpha);
        }
        gSPDisplayList(gDisplayListHead++, dl_ia_text_end);
        top -= h + 2;
    }
}
#endif /* PSP_NETPLAY */

static void psp_opt_close_snd(int snd) {
    sOpen = 0;
    sCapture = -1;
    if (sFsMode) {
        const int st = psp_netplay_state();
        sFsWaitRelease = 1; /* the button that closed it must not also click on the file under the hand */
        if (st == PSP_NP_SEARCHING || st == PSP_NP_ERROR || (st == PSP_NP_JOINING && sFsJoining && !sFsStart)) {
            psp_netplay_leave(); /* (stops looking for rooms / joining one; a room that is up stays) */
        }
        sFsJoining = 0;
        sFsHsDirty = 0; /* (the rules are written below with the rest) */
    }
    if (sSndDirty) {
        /* same as when choosing it in the file menu: it is stored in the save file (a single write, on close) */
        save_file_set_sound_mode(sSndMode);
        sSndDirty = 0;
    }
    psp_options_save_file(sCfgName);
    play_sound(snd, gDefaultSoundArgs);
}
static void psp_opt_close(void) {
    psp_opt_close_snd(sFsMode ? SOUND_MENU_CAMERA_ZOOM_OUT : SOUND_MENU_PAUSE_2);
}

/* Closes the options menu from outside (the pause it lives in was closed by the game: see psp_close_pause_menu in ingame_menu.c). */
void psp_options_abort(void) {
    if (sOpen && !sFsMode) {
        psp_opt_close();
    }
}

/* On close, this very frame is drawn by the normal pause (darkened, coins, course options): if it drew nothing, one frame of the scene would be seen
 * undarkened (flicker). The buttons that closed the menu are removed so the pause does not read them (START/A would unpause it). */
static int psp_opt_closed_frame(struct Controller *c) {
    c->buttonPressed &= ~(START_BUTTON | A_BUTTON | B_BUTTON | Z_TRIG | R_TRIG);
    return 0;
}

static void psp_opt_enter_page(int page, int sel) {
    const int old = sPage;
    if (page == PG_TV || page == PG_AUDIO) {
        (void) psp_dve_probe(); /* loads the TV module (only once) to know whether the "TV Output" row can be used */
    }
    sPage = page;
    sSel = sel;
    sScroll = 0;
    if (sSel > PAGE_VIS - 1) {
        sScroll = sSel - (PAGE_VIS - 1);
    }
    sPrevX = sPrevY = sTimeX = sTimeY = 0;
    /* the new page slides in: from above going back to the main list, from below going into a section (L / R set their own slide) */
    psp_opt_anim_snap();
    sAnimFade = 1;
    sAnimX = 0.0f;
    sAnimY = (page == PG_MAIN) ? ANIM_SLIDE_SEC : ((old == PG_MAIN) ? -ANIM_SLIDE_SEC : -ANIM_SLIDE_SEC * 0.67f);
    play_sound(SOUND_MENU_CHANGE_SELECT, gDefaultSoundArgs);
}

/* back to the main list, on the row of the page being left */
static void psp_opt_back_to_main(int entry) {
    const u8 *rows;
    int n;
    sPage = PG_MAIN;
    rows = psp_opt_page_rows(&n);
    psp_opt_enter_page(PG_MAIN, psp_opt_row_index(rows, n, entry));
}

/* enters a tab; Packs opens on the pack in use */
static void psp_opt_enter_tab(int page) {
    int sel = 0;
    if (page == PG_PACKS) {
        (void) psp_opt_texpacks();
        sel = (sVal[OPT_TEXPACK] < PACK_ROWS) ? sVal[OPT_TEXPACK] : 0;
    }
    psp_opt_enter_page(page, sel);
}

/* 1 = the Options menu is open on the pause screen (the HUD leaves the top middle to its title) */
int psp_options_pause_is_open(void) {
    return sOpen && !sFsMode;
}

/* a TV change that reverted by itself (the 480p test expired or was cancelled, or the output could not be routed): the row shows what really happens */
static void psp_opt_tv_revert_check(void) {
    const int rv = gfx_scegu_tv_take_revert();
    if (rv >= 0 && rv != sVal[OPT_TVOUT]) {
        sVal[OPT_TVOUT] = rv;
        psp_opt_apply();
        psp_options_save_file(NULL);
        play_sound(SOUND_MENU_CAMERA_BUZZ, gDefaultSoundArgs);
    }
}

/* opens the menu on its main list: fs = 1 on the file select (SELECT), 0 on the pause (R) */
static void psp_opt_open(int fs) {
    sOpen = 1;
    sFsMode = fs;
    sFsJoining = 0;
    sFsHsDirty = 0;
    sPage = PG_MAIN;
    sSel = 0;
    sScroll = 0;
    sJustOpened = 1;
    sCapture = -1;
    sWaitRelease = 0;
    sPrevX = sPrevY = sTimeX = sTimeY = 0;
    sPrevRaw = gPspRawButtons; /* what is being pressed on opening (R / SELECT) does not count */
    psp_opt_anim_snap();
    sNcPoll = 0;
    sNoCable = (psp_opt_tv_ready() && psp_dve_cable_state() == 0); /* (the TV page's rows are right from the first frame) */
    sAnimFade = 0;
    sAnimX = 0.0f;
    sAnimY = -ANIM_SLIDE_OPEN; /* it slides in from below the screen */
    sVal[OPT_SHOWFPS] = gRenderFPS ? 1 : 0;
    sSndMode = save_file_get_sound_mode();
    if (sSndMode > 2) {
        sSndMode = 0;
    }
    sSndDirty = 0;
    play_sound(SOUND_MENU_CAMERA_ZOOM_IN, gDefaultSoundArgs);
}

static int psp_opt_input(struct Controller *c);

int psp_options_pause_frame(int can_open) {
    struct Controller *c = gPlayer3Controller;

    psp_options_poll();
    psp_opt_tv_revert_check();

    if (!sOpen) {
        if (!can_open || !(c->buttonPressed & R_TRIG)
            || (c->buttonDown & (L_TRIG | Z_TRIG | B_BUTTON | A_BUTTON | START_BUTTON))) {
            return 0;
        }
        psp_opt_open(0);
    } else if (sFsMode) {
        return 0; /* (open on the file select: not the pause's) */
    }
    if (!psp_opt_input(c)) {
        return psp_opt_closed_frame(c);
    }
    psp_opt_draw();
    return 1;
}

#if PSP_NETPLAY
/* Join a Game (file select): looks for rooms again */
static void psp_opt_fs_browse(void) {
    const int st = psp_netplay_state();
    if (st == PSP_NP_ERROR || st == PSP_NP_JOINING) {
        psp_netplay_leave();
    }
    sFsJoining = 0;
    psp_netplay_browse();
    play_sound(SOUND_MENU_CLICK_FILE_SELECT, gDefaultSoundArgs);
}
#endif

/* One game tick of the open menu's buttons (pause and file select alike). 0 = it closed. */
static int psp_opt_input(struct Controller *c) {
    const u8 *rows;
    (void) c;
    unsigned int raw, pressed;
    int n, dx, dy;

#if PSP_NETPLAY
    if (!sFsMode && (sPage == PG_NET || sPage == PG_RULES) && !psp_netplay_in_room()) {
        /* the room ended with its page open: back to the main page (where the Multiplayer row is gone too) */
        sPage = PG_MAIN;
        sSel = 0;
        sScroll = 0;
    }
    if (!sFsMode && sPage == PG_MAIN && sSel >= (int) sizeof(sPgMainSolo) && !psp_netplay_in_room()) {
        sSel = (int) sizeof(sPgMainSolo) - 1;
    }
    if (sFsMode && sPage == PG_ROOMS && sFsJoining) {
        if (psp_netplay_state() == PSP_NP_CONNECTED && psp_netplay_save_override()) {
            /* the host's save file is in: the game starts with it (psp_netplay_adopt_host_save put it in the current file) */
            sFsStart = (gCurrSaveFileNum >= 1 && gCurrSaveFileNum <= NUM_SAVE_FILES) ? gCurrSaveFileNum : 1;
            psp_opt_close_snd(SOUND_MENU_STAR_SOUND);
            return 0;
        }
        if (psp_netplay_state() == PSP_NP_ERROR) {
            sFsJoining = 0; /* (the status line says why; Search Again / B) */
        }
    }
#endif
    /* (the TV Output page opens without a cable too: its rows are grey and the description box says why) */

    raw = gPspRawButtons;
    pressed = raw & ~sPrevRaw;
    sPrevRaw = raw;
    rows = psp_opt_page_rows(&n);
    if (sSel >= n) {
        sSel = n - 1;
    }
    if (sPage != PG_MAIN && sScroll > ((n > PAGE_VIS) ? n - PAGE_VIS : 0)) {
        sScroll = (n > PAGE_VIS) ? n - PAGE_VIS : 0;
    }
    if (sExitConfirm > 0 && (--sExitConfirm == 0 || sPage != PG_MAIN || rows[sSel] != ROW_EXITTITLE)) {
        sExitConfirm = 0; /* (the second X did not come, or the cursor left the row) */
    }

    if (sJustOpened) {
        sJustOpened = 0;
    } else if (sWaitRelease) {
        /* the mapping just changed with buttons still held: nothing is done until they are all released */
        if (!(raw & BINDABLE)) {
            sWaitRelease = 0;
        }
    } else if (sCapture >= 0) {
        if (pressed & BINDABLE) {
            int k;
            for (k = 0; k < NUM_PHYS; k++) {
                if (pressed & sPhys[k].mask) {
                    psp_opt_bind(sCapture, sPhys[k].mask);
                    break;
                }
            }
            sCapture = -1;
            sWaitRelease = 1;
            play_sound(SOUND_MENU_CLICK_FILE_SELECT, gDefaultSoundArgs);
        } else if (--sCaptureTimer <= 0) {
            sCapture = -1; /* nobody pressed anything: cancelled */
            play_sound(SOUND_MENU_CAMERA_BUZZ, gDefaultSoundArgs);
        }
    } else if (gfx_scegu_tv_probation_left() > 0) {
        /* 480p test (the TV may not show it): A confirms, B cancels; with no answer in 10 s it goes back to the previous mode by itself. Nothing else does anything. */
        if (pressed & configKeyA) {
            gfx_scegu_tv_confirm();
            psp_options_save_file(NULL);
            play_sound(SOUND_MENU_CLICK_FILE_SELECT, gDefaultSoundArgs);
        } else if (pressed & configKeyB) {
            gfx_scegu_tv_cancel();
        }
    } else {
        if (psp_opt_tab_index(sPage) >= 0 && (pressed & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER))) {
            /* L / R: the previous / next page of the section; at the first / last one the title shakes (no wrap-around). In a section the R button
             * does not close the menu: START does, and B goes back to the list. */
            const int dir = (pressed & PSP_CTRL_RTRIGGER) ? 1 : -1;
            const int pg = psp_opt_tab_step(dir);
            if (pg >= 0) {
                psp_opt_enter_tab(pg);
                sAnimY = 0.0f;
                sAnimX = ANIM_SLIDE_TAB * (f32) dir; /* it comes from the side of the button */
            } else if (psp_opt_tab_count() > 1) {
                sTitleShake = 1.0f;
                play_sound(SOUND_MENU_CAMERA_BUZZ, gDefaultSoundArgs);
            }
            return 1;
        }
        /* START closes it (and R on the pause, SELECT on the file select, the buttons that open it) */
        if (pressed & (configKeyStart | (sFsMode ? (PSP_CTRL_START | PSP_CTRL_SELECT) : configKeyR))) {
            psp_opt_close();
            return 0;
        }
        if (pressed & configKeyB) {
            if (sPage == PG_MAIN) {
                psp_opt_close();
                return 0;
            }
#if PSP_NETPLAY
            if (sPage == PG_RULES) {
                psp_opt_enter_page(PG_NET, psp_opt_row_index(sPgNet, (int) sizeof(sPgNet), ROW_NETRULES));
            } else if (sPage == PG_HOST) {
                if (sFsHsDirty) {
                    psp_options_save_file(NULL);
                    sFsHsDirty = 0;
                }
                psp_opt_enter_page(PG_NET, psp_opt_row_index(sPgNetFs, (int) sizeof(sPgNetFs), ROW_NETHOST));
            } else if (sPage == PG_ROOMS && sFsJoining) {
                psp_opt_fs_browse(); /* (stops joining: back to the list) */
            } else if (sPage == PG_ROOMS) {
                psp_netplay_leave(); /* (stops looking for rooms) */
                psp_opt_enter_page(PG_NET, psp_opt_row_index(sPgNetFs, (int) sizeof(sPgNetFs), ROW_NETJOIN));
            } else
#endif
            {
                psp_opt_back_to_main(psp_opt_page_entry(sPage)); /* the section's row on the main list */
            }
            return 1;
        }
#if PSP_NETPLAY
        if (sPage == PG_ROOMS && (pressed & PSP_CTRL_TRIANGLE)) {
            if (sFsBusy) {
                play_sound(SOUND_MENU_CAMERA_BUZZ, gDefaultSoundArgs);
            } else {
                psp_opt_fs_browse(); /* Triangle: Search Again from any row */
            }
            return 1;
        }
#endif

        dy = 0;
        dx = 0;
        if (gPspRawStickY > 50 || (raw & PSP_CTRL_UP)) dy = -1;
        if (gPspRawStickY < -50 || (raw & PSP_CTRL_DOWN)) dy = 1;
        if (gPspRawStickX > 50 || (raw & PSP_CTRL_RIGHT)) dx = 1;
        if (gPspRawStickX < -50 || (raw & PSP_CTRL_LEFT)) dx = -1;
        dy = psp_opt_repeat(dy, &sPrevY, &sTimeY);
        dx = psp_opt_repeat(dx, &sPrevX, &sTimeX);

        {
            const int ns = psp_opt_nav_vis(sSel, dy, n, &sScroll, (sPage == PG_MAIN) ? n : PAGE_VIS);
            if (ns >= 0) {
                sSel = ns;
                play_sound(SOUND_MENU_CHANGE_SELECT, gDefaultSoundArgs);
            }
        }
        if (dx != 0) {
            const int row = rows[sSel];
            if (psp_opt_row_grey(row) && !psp_opt_is_action(row) && row != OPT_TVOUT) {
                play_sound(SOUND_MENU_CAMERA_BUZZ, gDefaultSoundArgs); /* greyed out: it cannot be changed now (TV Output says why itself) */
                sRowShake = 1.0f;
            } else if (psp_opt_is_action(row) || (row >= ROW_BIND0 && row < ROW_BIND0 + NUM_BINDS)) {
                psp_opt_change(row, dx, 0); /* (left / right do nothing there) */
            } else {
                char before[64];
                snprintf(before, sizeof(before), "%s", psp_opt_value_text(row));
                psp_opt_change(row, dx, 0);
                if (strcmp(before, psp_opt_value_text(row)) != 0) {
                    sValShake = 1.0f; /* the new value hops */
                } else {
                    sRowShake = 1.0f; /* the first / last value (or one that can't be picked now): the row shakes */
                    if (sTimeX == 0 && row != OPT_TVOUT) {
                        play_sound(SOUND_MENU_CAMERA_BUZZ, gDefaultSoundArgs); /* the same buzz as the first / last page (once per press, not while held; TV Output plays its own) */
                    }
                }
            }
        }
        if (pressed & configKeyA) {
            const int row = rows[sSel];
            if (row == ROW_SECSYS) {
                psp_opt_enter_tab(sSecSys[0]);
            } else if (row == ROW_SECGAME) {
                psp_opt_enter_tab(sSecGame[0]);
            } else if (row == ROW_VIDEO) {
                psp_opt_enter_page(PG_VIDEO, 0);
            } else if (row == ROW_DISPLAY) {
                psp_opt_enter_page(PG_DISPLAY, 0);
            } else if (row == ROW_DISPRESET) {
                psp_opt_reset_display();
                play_sound(SOUND_MENU_CHANGE_SELECT, gDefaultSoundArgs);
            } else if (row == ROW_AUDIO) {
                psp_opt_enter_page(PG_AUDIO, 0);
            } else if (row == ROW_CONTROLS) {
                psp_opt_enter_page(PG_CTRL, 0);
            } else if (row == ROW_GAMEPLAY) {
                psp_opt_enter_page(PG_GAMEPLAY, 0);
            } else if (row == ROW_PACKS) {
                psp_opt_enter_tab(PG_PACKS);
            } else if (IS_PACK_ROW(row)) {
                if (row - ROW_PACK0 != sVal[OPT_TEXPACK]) {
                    sVal[OPT_TEXPACK] = row - ROW_PACK0; /* (the textures are made again from the next frame on: psp_opt_apply) */
                    gPspOptChanges++;
                    psp_opt_apply();
                }
                play_sound(SOUND_MENU_CHANGE_SELECT, gDefaultSoundArgs);
            } else if (row == ROW_GPRESET) {
                if (psp_opt_row_grey(row)) {
                    play_sound(SOUND_MENU_CAMERA_BUZZ, gDefaultSoundArgs); /* (the pause: Gameplay is changed on the file select) */
                    sRowShake = 1.0f;
                } else {
                    psp_opt_reset_gameplay();
                    play_sound(SOUND_MENU_CHANGE_SELECT, gDefaultSoundArgs);
                }
            } else if (row == ROW_TVPAGE) {
                if (psp_opt_tv_access_now()) {
                    sTvAcc = 1;
                    psp_opt_enter_page(PG_TV, 0);
                } else {
                    play_sound(SOUND_MENU_CAMERA_BUZZ, gDefaultSoundArgs); /* no video cable (or no TV module): not entered */
                }
            } else if (row == ROW_EXITTITLE) {
                if (psp_opt_row_grey(row)) {
                    play_sound(SOUND_MENU_CAMERA_BUZZ, gDefaultSoundArgs);
                } else if (sExitConfirm == 0) {
                    sExitConfirm = 90; /* ~3 s to press X again (the label says so) */
                    play_sound(SOUND_MENU_CHANGE_SELECT, gDefaultSoundArgs);
                } else {
                    extern void psp_exit_to_title(void); /* level_update.c */
                    sExitConfirm = 0;
                    psp_opt_close();
                    psp_exit_to_title();
                    return 0;
                }
            } else if (row == ROW_NETPAGE) {
#if PSP_NETPLAY
                if (psp_opt_row_grey(row)) {
                    /* (file select) the multiplayer needs the WLAN switch on; a PSP Street has no WLAN at all */
                    sFsWlan = psp_netplay_wlan_on(); /* (read again: it may have been turned on a moment ago) */
                    if (!sFsWlan) {
                        play_sound(SOUND_MENU_CAMERA_BUZZ, gDefaultSoundArgs);
                        psp_np_hud_notice(psp_netplay_wlan_hw() ? PSP_NP_NOTE_WLAN_OFF : PSP_NP_NOTE_NO_WLAN);
                        sRowShake = 1.0f;
                        return 1;
                    }
                }
#endif
                psp_opt_enter_page(PG_NET, 0);
#if PSP_NETPLAY
            } else if (row == ROW_NETRULES) {
                psp_opt_enter_page(PG_RULES, 0);
            } else if (sFsMode && row == ROW_NETHOST) {
                if (psp_fs_in_room()) {
                    psp_netplay_leave();
                    play_sound(SOUND_MENU_CLICK_FILE_SELECT, gDefaultSoundArgs);
                } else if (sFsHostPending) {
                    sFsHostPending = 0; /* Cancel Hosting */
                    play_sound(SOUND_MENU_CLICK_FILE_SELECT, gDefaultSoundArgs);
                } else {
                    psp_opt_enter_page(PG_HOST, 0); /* Host a Game: its rules first (Open Room is the first row) */
                    sFsHsDirty = 0;
                }
            } else if (sFsMode && row == ROW_NETJOIN) {
                if (psp_opt_row_grey(row)) {
                    play_sound(SOUND_MENU_CAMERA_BUZZ, gDefaultSoundArgs);
                } else {
                    sFsHostPending = 0;
                    sFsRoomCount = 0;
                    psp_opt_enter_page(PG_ROOMS, 0);
                    psp_opt_fs_browse();
                }
            } else if (row == ROW_HOSTOPEN) {
                if (sFsHsDirty) {
                    psp_options_save_file(NULL);
                    sFsHsDirty = 0;
                }
                sFsHostPending = 1; /* the room opens when a file is picked (psp_options_fs_file_chosen) */
                psp_opt_close_snd(SOUND_MENU_CLICK_FILE_SELECT);
                return 0;
            } else if (row == ROW_ROOMSEARCH) {
                if (sFsBusy) {
                    play_sound(SOUND_MENU_CAMERA_BUZZ, gDefaultSoundArgs);
                } else {
                    psp_opt_fs_browse();
                }
            } else if (IS_ROOM_ROW(row)) {
                if (psp_opt_row_grey(row) || sFsJoining) {
                    play_sound(SOUND_MENU_CAMERA_BUZZ, gDefaultSoundArgs);
                    sRowShake = 1.0f;
                } else {
                    psp_netplay_join_room(row - ROW_ROOM0);
                    sFsJoining = 1;
                    play_sound(SOUND_MENU_CLICK_FILE_SELECT, gDefaultSoundArgs);
                }
#endif
            } else if (row == ROW_NETHOST || row == ROW_NETJOIN || row == ROW_NETLEAVE) {
                if (psp_opt_net_grey(row)) {
                    play_sound(SOUND_MENU_CAMERA_BUZZ, gDefaultSoundArgs);
                } else {
                    if (row == ROW_NETHOST) psp_netplay_host();
                    else if (row == ROW_NETJOIN) psp_netplay_join();
                    else psp_netplay_leave();
                    play_sound(SOUND_MENU_CLICK_FILE_SELECT, gDefaultSoundArgs);
                }
            } else if (row == ROW_AUDRESET) {
                psp_opt_reset_audio();
                play_sound(SOUND_MENU_CHANGE_SELECT, gDefaultSoundArgs);
            } else if (row == ROW_TVRESET) {
                if (psp_opt_tv_row_off(row)) {
                    play_sound(SOUND_MENU_CAMERA_BUZZ, gDefaultSoundArgs); /* with TV Output at Off it is useless */
                } else {
                    psp_opt_reset_tv();
                    play_sound(SOUND_MENU_CHANGE_SELECT, gDefaultSoundArgs);
                }
            } else if (row == OPT_RESET) {
                psp_opt_reset();
                play_sound(SOUND_MENU_CHANGE_SELECT, gDefaultSoundArgs);
            } else if (row == ROW_CTRLRESET) {
                psp_opt_reset_controls();
                play_sound(SOUND_MENU_CHANGE_SELECT, gDefaultSoundArgs);
            } else if (row >= ROW_BIND0 && row < ROW_BIND0 + NUM_BINDS) {
                sCapture = row - ROW_BIND0;
                sCaptureTimer = CAPTURE_TICKS;
                play_sound(SOUND_MENU_CHANGE_SELECT, gDefaultSoundArgs);
            } else if (psp_opt_row_grey(row)) {
                play_sound(SOUND_MENU_CAMERA_BUZZ, gDefaultSoundArgs);
            } else if (row == OPT_TVOUT && sVal[OPT_TVOUT] > 0) {
                /* A on TV Output with a TV mode on: the picture is routed to the TV again. The game already does it by itself (cable plugged in again,
                 * the system taking the output back); this is the manual way when the cable cannot be read */
                gfx_scegu_tv_reconnect();
                play_sound(SOUND_MENU_CLICK_FILE_SELECT, gDefaultSoundArgs);
            } else {
                psp_opt_change(row, 1, 1);
            }
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ the Options menu on the file select (SELECT)
 *
 * The same menu as the pause's (psp_opt_input / psp_opt_draw), opened before a file is picked: there the Gameplay page can be changed (in the pause
 * it is grey: a game's rules are set before it starts) and the Multiplayer page hosts and joins rooms:
 *  - Host a Game: its page picks the room's rules, then Open Room goes back to the files; the room opens when a file is picked, and that file is the
 *    room's (the one the other player gets). As in sm64coopdx, the host sets the rules before the room is made and both players then only see them.
 *  - Join a Game: the rooms around are listed with their host's nickname and character, the players and the version (see psp_netplay_browse); picking one
 *    joins it and, once the host's save file has arrived, the game starts with it.
 *  - Character: the one this player plays as. */

/* left-aligned text (psp_opt_text centers it); grey: a hint that cannot be used right now */
static void psp_fs_text_left_a(s16 x, s16 y, const char *txt, int grey, u8 alpha) {
    u8 buf[96];
    psp_opt_str(buf, txt, sizeof(buf));
    gDPSetEnvColor(gDisplayListHead++, 0, 0, 0, alpha);
    print_generic_string(x + 1, y - 1, buf);
    gDPSetEnvColor(gDisplayListHead++, grey ? 150 : 255, grey ? 150 : 255, grey ? 150 : 255, alpha);
    print_generic_string(x, y, buf);
}

/* The "SELECT: Options" hint: shown for ~3 s each time the file select comes up, then it fades out (it would only be in the way). Measured in real time
 * from the first call of psp_options_fs_update; a gap of more than 0.5 s between calls means the file select was left and entered again. */
#define FS_HINT_US 3000000U
#define FS_HINT_FADE_US 500000U
static u32 sFsHintStart, sFsHintLast;
static unsigned int sFsPrevRaw;

/* 1 while the menu is open (or its closing button is still held): the file select then neither moves its hand nor takes its buttons */
int psp_options_fs_is_open(void) {
    return (sOpen && sFsMode) || sFsWaitRelease;
}

/* Once per game tick of the file select (lvl_update_obj_and_load_file_selected; the buttons are read here and not when drawing: a frame that is not drawn
 * would lose a press). can_open: the file select is on its main screen with nothing selected. */
void psp_options_fs_update(int can_open) {
    const unsigned int raw = gPspRawButtons;
    const unsigned int pressed = raw & ~sFsPrevRaw;

    psp_options_poll();
    sFsPrevRaw = raw;
    {
        const u32 now = sceKernelGetSystemTimeLow();
        if (sFsHintLast == 0 || now - sFsHintLast > 500000U) {
            sFsHintStart = now; /* (the file select was just entered) */
        }
        sFsHintLast = now;
    }
#if PSP_NETPLAY
    sFsRoomCount = psp_netplay_rooms(sFsRooms, PSP_NP_MAX_ROOMS, &sFsBusy);
    if (--sFsWlanPoll <= 0) {
        sFsWlanPoll = 15; /* (~0.5 s: the query is a call into the radio driver) */
        sFsWlan = psp_netplay_wlan_on();
    }
    {
        const int onNet = sOpen && sFsMode && (sPage == PG_NET || sPage == PG_HOST || sPage == PG_ROOMS);
        if (!sFsWlan && (onNet || sFsHostPending) && !psp_netplay_in_room() && !sFsJoining) {
            /* the switch was turned off on a Multiplayer page (or with a room about to be hosted): there is nothing they can do, back to the list,
             * and a notice says why */
            if (psp_netplay_state() != PSP_NP_OFF) {
                psp_netplay_leave(); /* (stops looking for rooms) */
            }
            sFsHostPending = 0;
            if (onNet) {
                if (sFsHsDirty) {
                    psp_options_save_file(NULL);
                    sFsHsDirty = 0;
                }
                psp_opt_back_to_main(ROW_NETPAGE);
            }
            if (psp_netplay_state() != PSP_NP_ERROR) {
                psp_np_hud_notice(PSP_NP_NOTE_WLAN_OFF); /* (an error means the network already said it) */
            }
        }
    }
#else
    sFsWlan = 0;
#endif
    if (sFsWaitRelease && !(raw & (configKeyA | configKeyB | configKeyStart | PSP_CTRL_START | PSP_CTRL_SELECT))) {
        sFsWaitRelease = 0;
    }

    if (!sOpen) {
        if (can_open && !sFsWaitRelease && (pressed & PSP_CTRL_SELECT)) {
            psp_opt_open(1);
        }
        return;
    }
    if (!sFsMode) {
        return; /* (cannot happen: the pause's is closed when the file select comes up) */
    }
    psp_opt_tv_revert_check();
    if (!psp_opt_input(gPlayer3Controller)) {
        gPlayer3Controller->buttonPressed = 0; /* (the file select must not take the press that closed it) */
    }
}

/* Once per drawn frame of the file select (geo_file_select_strings_and_menu_cursor): the menu while it is open, otherwise the SELECT hint (inside the
 * frame, under the buttons, like Star Road's) and what is going on when a room is being hosted or is up. */
void psp_options_fs_draw(void) {
    if (sOpen && sFsMode) {
        /* the file select draws with the depth test on (its background is a 3D plane): without turning it off the menu ends up behind it. The file
         * select is brighter than a paused game: a darker backdrop under the pause menu's */
        gSPClearGeometryMode(gDisplayListHead++, G_ZBUFFER);
        psp_opt_box(GFX_DIMENSIONS_FROM_LEFT_EDGE(0), SCREEN_HEIGHT, GFX_DIMENSIONS_FROM_RIGHT_EDGE(0) - GFX_DIMENSIONS_FROM_LEFT_EDGE(0), SCREEN_HEIGHT, 0, 0, 0,
                    170);
        psp_opt_draw();
        gSPSetGeometryMode(gDisplayListHead++, G_ZBUFFER);
        return;
    }
    gSPDisplayList(gDisplayListHead++, dl_ia_text_begin);
    /* (where Star Road puts its Hard Mode lines: bottom left, over the frame's edge). The host's line stays while a room is about to open or is open; the
     * SELECT hint only for its first seconds, and never at the same time */
    if (sFsHostPending) {
        psp_fs_text_left_a(21, 10, LT(sTrFs[1]), 0, 255);
    } else if (psp_fs_in_room()) {
        psp_fs_text_left_a(21, 10, LT(sTrFs[11]), 0, 255);
    } else if (sFsHintLast != 0 && sceKernelGetSystemTimeLow() - sFsHintStart < FS_HINT_US) {
        const u32 left = FS_HINT_US - (sceKernelGetSystemTimeLow() - sFsHintStart);
        const u8 alpha = (left >= FS_HINT_FADE_US) ? 255 : (u8) (255U * (left / 1000U) / (FS_HINT_FADE_US / 1000U));
        psp_fs_text_left_a(21, 10, LT(sTrFs[0]), 0, alpha);
    }
    gSPDisplayList(gDisplayListHead++, dl_ia_text_end);
}

/* A file was picked on the file select: if "Host a Game" was chosen, the room opens now (with this file). */
void psp_options_fs_file_chosen(int fileNum) {
    (void) fileNum;
    if (sFsHostPending) {
        sFsHostPending = 0;
        psp_netplay_host();
    }
}

/* The file the game must start with now (a room was joined from the file select), 0 = none. */
int psp_options_fs_start(void) {
    const int f = sFsStart;
    sFsStart = 0;
    return f;
}

/* The character chosen on the Multiplayer page (PSP_CHAR_*): the one this player plays as in a room */
int psp_options_np_character(void) {
    return sVal[OPT_NETCHAR];
}

/* The client picked the character the host plays as (the host keeps it): it moves to the next free one, and the Character row shows it */
void psp_options_np_character_bump(int taken) {
    int v = sVal[OPT_NETCHAR];
    do {
        v = (v + 1) % PSP_CHAR_COUNT;
    } while (v == taken);
    sVal[OPT_NETCHAR] = v;
    gPspOptChanges++;
}

/* Sets "TV Output" to this value ONLY for this session (does not save the file): the game booted with the console already in its native TV mode. */
void psp_options_tv_set(int mode) {
    sVal[OPT_TVOUT] = mode;
    psp_opt_apply();
}

void psp_options_tv_off(void) {
    sVal[OPT_TVOUT] = 0;
    psp_opt_apply();
    psp_options_save_file(NULL);
}

#endif /* TARGET_PSP */
