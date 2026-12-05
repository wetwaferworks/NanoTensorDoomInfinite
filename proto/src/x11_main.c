/* x11_main.c: the interactive front end for Linux, on the
   OS-shipped Xlib only (XOpenDisplay, a simple window, keymap
   polling, XPutImage of a software-scaled buffer). No other
   libraries beyond libc and libm: no third-party code anywhere
   in this project.

   The game logic is the shared core (game.c): this file only
   moves input in and frames out, on the same fixed 1/60 s
   accumulator the headless tests use, and prints the same
   canonical event log.

   Usage:
     doom_x11 <wad> <level> [--test N]
     doom_x11 <wad> --seed N [--test N]

   Controls: W/S or Up/Down walk, A/D strafe, Left/Right or
   Q/E turn, Space or F fire, Shift run, Esc quit.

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
#include "game.h"
#include "genlib.h"
#include "img.h"
#include "hud.h"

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

/* Frames of "LEVEL N" banner still to show. Set by the event
   callback on EV_LEVEL_START, counted down once per rendered
   frame in the main loop. Presentation only. */
static int g_banner_frames = 0;

static void x11_log_event(void *ctx, int ev, int a, int b)
{
    game_t *g = g_game;
    (void)ctx;
    switch (ev) {
    case EV_LEVEL_START:
        g_banner_frames = 120; /* about two seconds at 60 fps */
        printf("event LEVEL_START level=%d gen=%d w=%d h=%d wall=%s door=%s enemy=%s\n",
               a, b, g->lv.w, g->lv.h, g->lv.wall_tex, g->lv.door_tex,
               g->lv.enemy_sprite);
        break;
    case EV_KEY:            printf("event KEY level=%d\n", g->level_no); break;
    case EV_DOOR_OPEN:      printf("event DOOR_OPEN level=%d cell=%d,%d\n", g->level_no, a, b); break;
    case EV_HEAL:           printf("event HEAL health=%d\n", a); break;
    case EV_DAMAGE:         printf("event DAMAGE health=%d armor=%d\n", a, b); break;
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
    double acc = 0.0;
    double last;
    int running = 1;
    int i;
    KeyCode kc_w, kc_a, kc_s, kc_d, kc_up, kc_down, kc_left, kc_right;
    KeyCode kc_q, kc_e, kc_shl, kc_shr, kc_space, kc_f, kc_esc;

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
    g_game = &g;
    if (use_seed) {
        if (game_init_chain(&g, seed, x11_log_event, NULL) != 0) {
            fprintf(stderr, "doom_x11: could not generate level 1\n");
            wad_free(&wad);
            return 1;
        }
    } else {
        if (level_load(levelpath, &lv) != 0) { wad_free(&wad); return 1; }
        if (game_init_fixed(&g, &lv, x11_log_event, NULL) != 0) {
            level_free(&lv);
            wad_free(&wad);
            return 1;
        }
        level_free(&lv);
    }
    if (scene_build(&wad, &g.lv, &sc) != 0) {
        game_free(&g);
        wad_free(&wad);
        return 1;
    }
    scene_level = g.level_no;

    fb = img_new(VW, VH);
    if (!fb) {
        scene_free(&sc);
        game_free(&g);
        wad_free(&wad);
        return 1;
    }

    dpy = XOpenDisplay(NULL);
    if (!dpy) {
        fprintf(stderr, "doom_x11: cannot open display\n");
        img_free(fb);
        scene_free(&sc);
        game_free(&g);
        wad_free(&wad);
        return 1;
    }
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
        scene_free(&sc);
        game_free(&g);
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
        scene_free(&sc);
        game_free(&g);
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

    last = now_seconds();
    while (running) {
        char keys[32];
        double dt, turn = 0.0, fwd = 0.0, strafe = 0.0, speed;
        int steps = 0;

        while (XPending(dpy)) {
            XEvent ev;
            XNextEvent(dpy, &ev);
            if (ev.type == ClientMessage &&
                (Atom)ev.xclient.data.l[0] == wm_delete)
                running = 0;
            if (ev.type == KeyPress &&
                XLookupKeysym(&ev.xkey, 0) == XK_Escape)
                running = 0;
        }
        if (!running) break;

        dt = now_seconds() - last;
        last = now_seconds();
        if (dt > 0.25) dt = 0.25;
        if (dt < 0) dt = 0;

        XQueryKeymap(dpy, keys);
        speed = (key_pressed(keys, kc_shl) ||
                 key_pressed(keys, kc_shr)) ? 5.4 : 3.2;
        if (key_pressed(keys, kc_w) || key_pressed(keys, kc_up))
            fwd += 1;
        if (key_pressed(keys, kc_s) || key_pressed(keys, kc_down))
            fwd -= 1;
        if (key_pressed(keys, kc_a)) strafe -= 1;
        if (key_pressed(keys, kc_d)) strafe += 1;
        if (key_pressed(keys, kc_left) || key_pressed(keys, kc_q))
            turn -= 1;
        if (key_pressed(keys, kc_right) || key_pressed(keys, kc_e))
            turn += 1;
        if (key_pressed(keys, kc_esc)) running = 0;

        if (test_frames > 0) {
            /* scripted motion for the smoke test: two fixed
               ticks per rendered frame, no wall clock input */
            turn = 0.6;
            fwd = 1.0;
            speed = 3.2;
            for (i = 0; i < 2; i++) {
                double dx = cos(g.pl.angle), dy = sin(g.pl.angle);
                g.pl.angle += turn * 2.4 * GAME_TICK_DT;
                game_tick(&g, dx * fwd * speed, dy * fwd * speed);
            }
        } else {
            /* one fire call per frame while the trigger is
               held; the game's own cooldown gates the rate */
            if (key_pressed(keys, kc_space) ||
                key_pressed(keys, kc_f))
                game_fire(&g);
            /* fixed-step accumulator: the game only ever sees
               1/60 s ticks, however the frames arrive */
            acc += dt;
            while (acc >= GAME_TICK_DT && steps < 8) {
                double dx = cos(g.pl.angle), dy = sin(g.pl.angle);
                double vx = (dx * fwd - dy * strafe) * speed;
                double vy = (dy * fwd + dx * strafe) * speed;
                g.pl.angle += turn * 2.4 * GAME_TICK_DT;
                game_tick(&g, vx, vy);
                acc -= GAME_TICK_DT;
                steps++;
            }
            if (steps == 8) acc = 0.0; /* drop time rather than spiral */
        }

        /* a chained level brings new art with it */
        if (g.level_no != scene_level) {
            scene_free(&sc);
            if (scene_build(&wad, &g.lv, &sc) != 0) {
                fprintf(stderr, "doom_x11: scene build failed\n");
                running = 0;
                break;
            }
            scene_level = g.level_no;
        }

        scene_render(&wad, &g.lv, &sc, &g.pl, fb, 66.0);
        scene_draw_weapon(&wad, &sc, fb, g.shot_flash > 0);
        hud_draw(fb, &g);
        if (g_banner_frames > 0) {
            hud_draw_banner(fb, g.level_no);
            g_banner_frames--;
        }

        /* framebuffer into the image buffer, nearest-neighbor
           2x, as 32-bit pixels (B,G,R,x byte order on the
           little-endian displays this targets) */
        {
            int x, y;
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
        }
        XPutImage(dpy, win, gc, ximg, 0, 0, 0, 0, SW, SH);
        XFlush(dpy);

        if (test_frames > 0) {
            frames_done++;
            if (frames_done >= test_frames) break;
        } else {
            usleep(1000);
        }
    }

    ximg->data = NULL; /* xbuf is freed below, not by XDestroyImage */
    XDestroyImage(ximg);
    free(xbuf);
    XFreeGC(dpy, gc);
    XDestroyWindow(dpy, win);
    XCloseDisplay(dpy);
    img_free(fb);
    scene_free(&sc);
    game_free(&g);
    wad_free(&wad);
    if (test_frames > 0) {
        printf("x11 test ok (%d frames)\n", frames_done);
        return 0;
    }
    return 0;
}
