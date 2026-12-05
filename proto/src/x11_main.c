/* x11_main.c: the interactive front end for Linux, on the
   OS-shipped Xlib only (XOpenDisplay, a simple window, keymap
   polling, XPutImage of a software-scaled buffer). No other
   libraries beyond libc and libm: no third-party code anywhere
   in this project.

   The game logic is the shared core (game.c). This file only
   moves input in and frames out, and prints the same
   canonical event log as the headless front end.

   THE LOOP is the same Timing Handshake pattern as the Win32
   front end (JD's spec): the sim runs at a fixed 256 ticks
   per second; input is sampled at the BEGINNING of the main
   loop and again at the END of it, and latched; the sim
   consumes only the latch at tick boundaries. Rendering runs
   on its own clock at 30 fps and samples the latest committed
   sim state; it never feeds back into the sim. Presentation
   is a single XPutImage of the fully composed frame (there
   is no separate clear step, so no intermediate state can
   reach the glass), and an Expose re-puts the last composed
   frame whole.

   THE RENDERER: the true-3D polygon renderer is the default;
   --raycast selects the DDA raycaster, which also takes any
   level whose 3D scene cannot be built. Keyboard-only here:
   there is no mouse look in this front end, so the pitch
   stays at zero and keyboard play is complete without it
   (mouse look, yaw and pitch both, is the Win32 front end).

   THE STATUS BAR is Doom's own, from the WAD's ST* lumps
   (hud.c); the build stamp rides at the top of the screen:
   game, renderer, sim rate, build.

   Usage:
     doom_x11 <wad> <level> [--3d|--raycast] [--test N]
     doom_x11 <wad> --seed N [--3d|--raycast] [--test N]

   SETTINGS: a DoomInfinite.ini beside the executable (see
   settings.h) is read once at startup; of its keys, only
   the starting renderer reaches this front end (it has no
   sound to mute or debug, no double-click mode to seed,
   and no record), and the command line wins over it.

   Controls: W/S or Up/Down walk, A/D strafe, Left/Right or
   Q/E turn, Space or F fire, Shift run, Esc quit.

   SOUND: this front end is silent (P2). The sound module is
   integrated in the Win32 front end; X11 keeps the same sim
   and the same logs, without the audio thread, rather than
   faking parity.

   --test N runs N frames with scripted motion through the
   real loop (window included), prints "x11 test ok" and
   exits 0. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include "wad.h"
#include "level.h"
#include "engine.h"
#include "render3d.h"
#include "game.h"
#include "genlib.h"
#include "img.h"
#include "hud.h"
#include "input.h"
#include "settings.h"
#include "build_stamp.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define VW 640
#define VH 400
#define SW (VW * 2) /* window size: nearest-neighbor 2x */
#define SH (VH * 2)

/* ---------------------------------------------------------------- */
/* Event log: the same canonical lines the headless front end    */
/* prints, so a windowed session and a test run read alike.      */
/* ---------------------------------------------------------------- */

static game_t *g_game;

/* Frames of "LEVEL N" banner still to show (60: two seconds
   at the 30 fps render rate), and rendered frames of damage
   grimace left for the status bar face (15: half a second).
   Both presentation only. */
static int g_banner_frames = 0;
static int g_grimace_frames = 0;

static void x11_log_event(void *ctx, int ev, int a, int b)
{
    game_t *g = g_game;
    (void)ctx;
    switch (ev) {
    case EV_LEVEL_START:
        g_banner_frames = 60; /* two seconds at 30 fps */
        printf("event LEVEL_START level=%d gen=%d w=%d h=%d wall=%s door=%s enemy=%s\n",
               a, b, g->lv.w, g->lv.h, g->lv.wall_tex, g->lv.door_tex,
               g->lv.enemy_sprite);
        break;
    case EV_KEY:            printf("event KEY level=%d\n", g->level_no); break;
    case EV_DOOR_OPEN:      printf("event DOOR_OPEN level=%d cell=%d,%d\n", g->level_no, a, b); break;
    case EV_HEAL:           printf("event HEAL health=%d\n", a); break;
    case EV_DAMAGE:
        g_grimace_frames = 15;
        printf("event DAMAGE health=%d armor=%d\n", a, b);
        break;
    case EV_DEATH:          printf("event DEATH deaths=%d\n", a); break;
    case EV_LEVEL_COMPLETE: printf("event LEVEL_COMPLETE level=%d\n", a); break;
    case EV_GEN_SKIP:
        printf("event GEN_SKIP index=%d verdict=%s\n", a,
               b == -1 ? "PARSE" : b == -2 ? "REVERIFY"
                                           : gen_verify_name(b));
        break;
    case EV_SHOT:           printf("event SHOT ammo=%d\n", a); break;
    case EV_DRYFIRE:        printf("event DRYFIRE\n"); break;
    case EV_ENEMY_HIT:      printf("event ENEMY_HIT enemy=%d enemy_health=%d\n", a, b); break;
    case EV_ENEMY_DOWN:     printf("event ENEMY_DOWN enemy=%d\n", a); break;
    case EV_AMMO_PICKUP:    printf("event AMMO_PICKUP ammo=%d\n", a); break;
    case EV_ARMOR_PICKUP:   printf("event ARMOR_PICKUP armor=%d\n", a); break;
    default: break;
    }
    fflush(stdout);
}

/* ---------------------------------------------------------------- */

static double now_seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static int key_pressed(const char keys[32], KeyCode kc)
{
    if (kc == 0) return 0;
    return (keys[kc / 8] & (1 << (kc % 8))) != 0;
}

/* ---------------------------------------------------------------- */
/* The input latch and the sim step: the latch is the shared
   tick-indexed latch of input.c (P3), the same one the Win32
   front end consumes. The sampler runs at the BEGINNING of
   the main loop and again at the END of it; a tick consumes
   the latch exactly as it stands at the tick boundary through
   input_apply_tick (fire, turn, move: the headless scripted
   driver's order). This front end has no mouse, so the latch
   carries keys only and the mouse fields stay zero. */

static input_latch_t g_latch;

static Display *g_dpy;
static KeyCode kc_w, kc_a, kc_s, kc_d, kc_up, kc_down, kc_left, kc_right;
static KeyCode kc_q, kc_e, kc_shl, kc_shr, kc_space, kc_f, kc_esc;
static int g_running = 1;

static void sample_input(void)
{
    char keys[32];
    tick_input_t k;
    XQueryKeymap(g_dpy, keys);
    memset(&k, 0, sizeof(k));
    k.speed_m = input_quantize((key_pressed(keys, kc_shl) ||
                                key_pressed(keys, kc_shr)) ? 5.4 : 3.2);
    if (key_pressed(keys, kc_w) || key_pressed(keys, kc_up))
        k.fwd_m += 1000;
    if (key_pressed(keys, kc_s) || key_pressed(keys, kc_down))
        k.fwd_m -= 1000;
    if (key_pressed(keys, kc_a)) k.strafe_m -= 1000;
    if (key_pressed(keys, kc_d)) k.strafe_m += 1000;
    if (key_pressed(keys, kc_left) || key_pressed(keys, kc_q))
        k.turn_m -= 1000;
    if (key_pressed(keys, kc_right) || key_pressed(keys, kc_e))
        k.turn_m += 1000;
    k.fire = key_pressed(keys, kc_space) || key_pressed(keys, kc_f);
    input_latch_sample(&g_latch, &k, 0, 0);
    if (key_pressed(keys, kc_esc)) g_running = 0;
}

static void run_tick(game_t *g)
{
    tick_input_t eff = input_latch_consume(&g_latch);
    input_apply_tick(g, &eff);
}

/* ---------------------------------------------------------------- */
/* Rendering: one frame from the latest committed sim state.   */
/* ---------------------------------------------------------------- */

static int g_use3d = 1;
static scene3d *g_sc3 = NULL;
static hud_art_t g_hudart;
static unsigned long g_anim = 0;

static void render_frame(game_t *g, const wadfile *wad,
                         const scene_t *sc, image *fb)
{
    int eff3d = g_use3d && g_sc3 && scene3d_has_walls(g_sc3);
    int ybase = VH - hud_bar_height(&g_hudart);
    char stamp[128];
    snprintf(stamp, sizeof(stamp),
             "NANOTENSOR DOOM INFINITE %s SIM %d TPS BUILD %s",
             eff3d ? "3D" : "DDA", GAME_TICK_RATE, BUILD_STAMP);
    if (eff3d) {
        camera3d cam;
        double fov_y = 2.0 * atan(tan(66.0 * M_PI / 360.0) /
                                  ((double)VW / VH));
        cam.px = g->pl.x;
        cam.py = 0.5;
        cam.pz = g->pl.y;
        cam.yaw = g->pl.angle;
        cam.pitch = g->pl.pitch;
        cam.fov_y = fov_y;
        render3d(g_sc3, &cam, fb);
        scene_draw_weapon_at(wad, sc, fb, g->shot_flash > 0,
                             VH / 2, ybase);
    } else {
        scene_render(wad, &g->lv, sc, &g->pl, fb, 66.0);
        scene_draw_weapon_at(wad, sc, fb, g->shot_flash > 0,
                             VH / 2, ybase);
    }
    hud_draw(fb, g, wad, &g_hudart, g_grimace_frames > 0,
             g_anim, stamp);
    if (g_banner_frames > 0)
        hud_draw_banner(fb, g->level_no);
}

int main(int argc, char **argv)
{
    wadfile wad;
    level lv;
    scene_t sc;
    game_t g;
    image *fb;
    Display *dpy;
    Window win;
    GC gc;
    XImage *ximg;
    unsigned long *xbuf;
    Atom wm_delete;
    int screen;
    int test_frames = 0;
    int frames_done = 0;
    int use_seed = 0;
    uint64_t seed = 0;
    const char *levelpath = NULL;
    int scene_level = -1;
    double acc = 0.0, render_acc = 0.0;
    double last;
    int running = 1;
    int have_frame = 0;
    int i;
    char *fargv[64];
    int fargc = 0;
    settings_t settings;
    char dir[SETTINGS_PATH_MAX];

    /* Settings latch first (see settings.h): only the
       starting renderer reaches this front end, and the
       command line wins over it. The directory tried first
       is the one the executable was invoked from. */
    settings_defaults(&settings);
    {
        const char *slash;
        size_t n = 0;
        dir[0] = 0;
        slash = strrchr(argv[0], '/');
        if (slash) {
            n = (size_t)(slash - argv[0]) + 1;
            if (n >= sizeof(dir)) n = sizeof(dir) - 1;
            memcpy(dir, argv[0], n);
            dir[n] = 0;
        }
    }
    if (settings_load(&settings, dir)) {
        if (settings.created)
            printf("doom_x11: no settings file; wrote the defaults to %s\n",
                   settings.source);
        printf("doom_x11: settings from %s\n", settings.source);
    }
    if (settings.renderer == SETTINGS_RENDERER_3D) g_use3d = 1;
    if (settings.renderer == SETTINGS_RENDERER_RAYCAST) g_use3d = 0;

    /* renderer flags are stripped wherever they appear */
    for (i = 0; i < argc && fargc < 64; i++) {
        if (strcmp(argv[i], "--3d") == 0) { g_use3d = 1; continue; }
        if (strcmp(argv[i], "--raycast") == 0) { g_use3d = 0; continue; }
        fargv[fargc++] = argv[i];
    }
    argc = fargc;
    argv = fargv;

    if (argc < 3) {
        fprintf(stderr, "usage: doom_x11 <wad> <level> [--test N]\n");
        fprintf(stderr, "       doom_x11 <wad> --seed N [--test N]\n");
        return 2;
    }
    if (strcmp(argv[2], "--seed") == 0) {
        char *end = NULL;
        if (argc < 4) {
            fprintf(stderr, "doom_x11: --seed needs a value\n");
            return 2;
        }
        seed = strtoull(argv[3], &end, 0);
        if (end == argv[3] || *end != 0) {
            fprintf(stderr, "doom_x11: bad seed %s\n", argv[3]);
            return 2;
        }
        use_seed = 1;
        if (argc >= 6 && strcmp(argv[4], "--test") == 0)
            test_frames = atoi(argv[5]);
    } else {
        levelpath = argv[2];
        if (argc >= 5 && strcmp(argv[3], "--test") == 0)
            test_frames = atoi(argv[4]);
    }

    if (wad_load(argv[1], &wad) != 0) {
        fprintf(stderr, "doom_x11: cannot load WAD %s\n", argv[1]);
        return 1;
    }
    if (hud_art_load(&wad, &g_hudart) != 0)
        printf("doom_x11: no ST* status bar art in this WAD;"
               " drawn HUD instead\n");
    g_game = &g;
    if (use_seed) {
        if (game_init_chain(&g, seed, x11_log_event, NULL) != 0) {
            fprintf(stderr, "doom_x11: could not generate level 1\n");
            hud_art_free(&g_hudart);
            wad_free(&wad);
            return 1;
        }
    } else {
        if (level_load(levelpath, &lv) != 0) {
            hud_art_free(&g_hudart);
            wad_free(&wad);
            return 1;
        }
        if (game_init_fixed(&g, &lv, x11_log_event, NULL) != 0) {
            level_free(&lv);
            hud_art_free(&g_hudart);
            wad_free(&wad);
            return 1;
        }
        level_free(&lv);
    }
    if (scene_build(&wad, &g.lv, &sc) != 0) {
        game_free(&g);
        hud_art_free(&g_hudart);
        wad_free(&wad);
        return 1;
    }
    scene_level = g.level_no;
    if (g_use3d) {
        g_sc3 = scene3d_build(&g.lv, &wad);
        if (!g_sc3 || !scene3d_has_walls(g_sc3))
            printf("doom_x11: 3D scene unavailable for level %d;"
                   " raycaster for this level\n", g.level_no);
    }
    printf("doom_x11: renderer: %s, sim %d TPS, frames 30 fps\n",
           (g_use3d && g_sc3 && scene3d_has_walls(g_sc3)) ? "3D" : "DDA",
           GAME_TICK_RATE);

    fb = img_new(VW, VH);
    if (!fb) {
        scene3d_free(g_sc3);
        scene_free(&sc);
        game_free(&g);
        hud_art_free(&g_hudart);
        wad_free(&wad);
        return 1;
    }

    dpy = XOpenDisplay(NULL);
    if (!dpy) {
        fprintf(stderr, "doom_x11: cannot open display\n");
        img_free(fb);
        scene3d_free(g_sc3);
        scene_free(&sc);
        game_free(&g);
        hud_art_free(&g_hudart);
        wad_free(&wad);
        return 1;
    }
    g_dpy = dpy;
    screen = DefaultScreen(dpy);
    win = XCreateSimpleWindow(dpy, RootWindow(dpy, screen), 0, 0,
                              SW, SH, 0,
                              BlackPixel(dpy, screen),
                              BlackPixel(dpy, screen));
    XStoreName(dpy, win, "NanoTensor Doom: Infinite");
    XSelectInput(dpy, win, ExposureMask | KeyPressMask |
                           StructureNotifyMask);
    wm_delete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(dpy, win, &wm_delete, 1);
    XMapWindow(dpy, win);
    gc = XCreateGC(dpy, win, 0, NULL);

    xbuf = (unsigned long *)malloc(sizeof(unsigned long) *
                                   (size_t)(SW * SH));
    if (!xbuf) {
        fprintf(stderr, "doom_x11: out of memory\n");
        XFreeGC(dpy, gc);
        XCloseDisplay(dpy);
        img_free(fb);
        scene3d_free(g_sc3);
        scene_free(&sc);
        game_free(&g);
        hud_art_free(&g_hudart);
        wad_free(&wad);
        return 1;
    }
    ximg = XCreateImage(dpy, DefaultVisual(dpy, screen),
                        (unsigned int)DefaultDepth(dpy, screen),
                        ZPixmap, 0, (char *)xbuf, SW, SH, 32, 0);
    if (!ximg) {
        fprintf(stderr, "doom_x11: cannot create image\n");
        free(xbuf);
        XFreeGC(dpy, gc);
        XCloseDisplay(dpy);
        img_free(fb);
        scene3d_free(g_sc3);
        scene_free(&sc);
        game_free(&g);
        hud_art_free(&g_hudart);
        wad_free(&wad);
        return 1;
    }

    kc_w = XKeysymToKeycode(dpy, XK_w);
    kc_a = XKeysymToKeycode(dpy, XK_a);
    kc_s = XKeysymToKeycode(dpy, XK_s);
    kc_d = XKeysymToKeycode(dpy, XK_d);
    kc_up = XKeysymToKeycode(dpy, XK_Up);
    kc_down = XKeysymToKeycode(dpy, XK_Down);
    kc_left = XKeysymToKeycode(dpy, XK_Left);
    kc_right = XKeysymToKeycode(dpy, XK_Right);
    kc_q = XKeysymToKeycode(dpy, XK_q);
    kc_e = XKeysymToKeycode(dpy, XK_e);
    kc_shl = XKeysymToKeycode(dpy, XK_Shift_L);
    kc_shr = XKeysymToKeycode(dpy, XK_Shift_R);
    kc_space = XKeysymToKeycode(dpy, XK_space);
    kc_f = XKeysymToKeycode(dpy, XK_f);
    kc_esc = XKeysymToKeycode(dpy, XK_Escape);

    input_latch_reset(&g_latch);
    last = now_seconds();
    while (running) {
        double dt;
        int ticks = 0;

        while (XPending(dpy)) {
            XEvent ev;
            XNextEvent(dpy, &ev);
            if (ev.type == ClientMessage &&
                (Atom)ev.xclient.data.l[0] == wm_delete)
                running = 0;
            if (ev.type == KeyPress &&
                XLookupKeysym(&ev.xkey, 0) == XK_Escape)
                running = 0;
            if (ev.type == Expose && have_frame) {
                /* re-put the last composed frame, whole */
                XPutImage(dpy, win, gc, ximg, 0, 0, 0, 0, SW, SH);
                XFlush(dpy);
            }
        }
        if (!running) break;

        dt = now_seconds() - last;
        last = now_seconds();
        if (dt > 0.25) dt = 0.25;
        if (dt < 0) dt = 0;

        if (test_frames > 0) {
            /* scripted motion for the smoke test: a fixed
               latch and exactly eight ticks per rendered
               frame, no wall clock input (about the ground
               the old two ticks at 60 TPS covered) */
            int n;
            tick_input_t keys;
            memset(&keys, 0, sizeof(keys));
            keys.turn_m = 600;
            keys.fwd_m = 1000;
            keys.speed_m = 3200;
            input_latch_sample(&g_latch, &keys, 0, 0);
            for (n = 0; n < 8; n++)
                run_tick(&g);
        } else {
            /* sample at the BEGINNING of the loop */
            sample_input();
            if (!g_running) running = 0;
            acc += dt;
            while (acc >= GAME_TICK_DT && ticks < 256) {
                run_tick(&g);
                acc -= GAME_TICK_DT;
                ticks++;
            }
            if (ticks == 256) acc = 0.0; /* drop time, never spiral */
            /* sample again at the END of the loop */
            sample_input();
            if (!g_running) running = 0;
        }

        /* a chained level brings new art with it */
        if (g.level_no != scene_level) {
            scene_free(&sc);
            scene3d_free(g_sc3);
            g_sc3 = NULL;
            if (scene_build(&wad, &g.lv, &sc) != 0) {
                fprintf(stderr, "doom_x11: scene build failed\n");
                running = 0;
                break;
            }
            scene_level = g.level_no;
            if (g_use3d) {
                g_sc3 = scene3d_build(&g.lv, &wad);
                if (!g_sc3 || !scene3d_has_walls(g_sc3))
                    printf("doom_x11: 3D scene unavailable for level %d;"
                           " raycaster for this level\n", g.level_no);
            }
        }

        /* render at 30 fps on its own clock (every iteration
           in test mode), from the latest committed sim state */
        render_acc += dt;
        if (test_frames > 0 || render_acc >= 1.0 / 30.0) {
            int x, y;
            if (render_acc > 2.0 / 30.0)
                render_acc = 0.0;
            else
                render_acc -= 1.0 / 30.0;
            render_frame(&g, &wad, &sc, fb);
            if (g_banner_frames > 0) g_banner_frames--;
            if (g_grimace_frames > 0) g_grimace_frames--;
            g_anim++;

            /* framebuffer into the image buffer, nearest-
               neighbor 2x, as 32-bit pixels (B,G,R,x byte
               order on the little-endian displays this
               targets); one XPutImage presents the whole
               composed frame */
            for (y = 0; y < VH; y++) {
                for (x = 0; x < VW; x++) {
                    const unsigned char *p = fb->rgb + (y * VW + x) * 3;
                    unsigned long px = ((unsigned long)p[0] << 16) |
                                       ((unsigned long)p[1] << 8) |
                                       (unsigned long)p[2];
                    xbuf[(2 * y) * SW + 2 * x] = px;
                    xbuf[(2 * y) * SW + 2 * x + 1] = px;
                    xbuf[(2 * y + 1) * SW + 2 * x] = px;
                    xbuf[(2 * y + 1) * SW + 2 * x + 1] = px;
                }
            }
            XPutImage(dpy, win, gc, ximg, 0, 0, 0, 0, SW, SH);
            XFlush(dpy);
            have_frame = 1;

            if (test_frames > 0) {
                frames_done++;
                if (frames_done >= test_frames) break;
            }
        }

        if (test_frames <= 0) usleep(1000);
    }

    ximg->data = NULL; /* xbuf is freed below, not by XDestroyImage */
    XDestroyImage(ximg);
    free(xbuf);
    XFreeGC(dpy, gc);
    XDestroyWindow(dpy, win);
    XCloseDisplay(dpy);
    img_free(fb);
    scene3d_free(g_sc3);
    scene_free(&sc);
    game_free(&g);
    hud_art_free(&g_hudart);
    wad_free(&wad);
    if (test_frames > 0) {
        printf("x11 test ok (%d frames)\n", frames_done);
        return 0;
    }
    return 0;
}
