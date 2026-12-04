/* doom_sdl: interactive front end. Walk levels with the
   keyboard, with the full gameplay loop (game.c) running in
   fixed steps under a real-time accumulator.
   Usage: doom_sdl <wad> <level> [--test N]
          doom_sdl <wad> --seed N [--test N]

   With a level file the game plays that level (the exit
   resets it fresh, health persists). With --seed it chains
   generated levels endlessly from that seed.

   Keys: W/S or Up/Down = forward/back, A/D = strafe,
         Left/Right arrows or Q/E = turn, Shift = run, Esc = quit.

   The HUD is drawn into the framebuffer with a tiny built-in
   3x5 glyph font (source data, no font assets): health bar
   and number, key indicator, level number, death count.

   --test N runs N frames with scripted motion through the
   real game loop (works with SDL_VIDEODRIVER=dummy for
   headless smoke tests), prints "sdl test ok" and exits 0. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <SDL.h>
#include "wad.h"
#include "level.h"
#include "engine.h"
#include "game.h"
#include "genlib.h"
#include "img.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define VW 640
#define VH 400

/* ---------------------------------------------------------------- */
/* Event log (same canonical lines as the headless front end)      */
/* ---------------------------------------------------------------- */

static game_t *g_game;

static void sdl_log_event(void *ctx, int ev, int a, int b)
{
    game_t *g = g_game;
    (void)ctx;
    switch (ev) {
    case EV_LEVEL_START:
        printf("event LEVEL_START level=%d gen=%d w=%d h=%d wall=%s door=%s enemy=%s\n",
               a, b, g->lv.w, g->lv.h, g->lv.wall_tex, g->lv.door_tex,
               g->lv.enemy_sprite);
        break;
    case EV_KEY:            printf("event KEY level=%d\n", g->level_no); break;
    case EV_DOOR_OPEN:      printf("event DOOR_OPEN level=%d cell=%d,%d\n", g->level_no, a, b); break;
    case EV_HEAL:           printf("event HEAL health=%d\n", a); break;
    case EV_DAMAGE:         printf("event DAMAGE health=%d\n", a); break;
    case EV_DEATH:          printf("event DEATH deaths=%d\n", a); break;
    case EV_LEVEL_COMPLETE: printf("event LEVEL_COMPLETE level=%d\n", a); break;
    case EV_GEN_SKIP:
        printf("event GEN_SKIP index=%d verdict=%s\n", a,
               b == -1 ? "PARSE" : b == -2 ? "REVERIFY"
                                           : gen_verify_name(b));
        break;
    default: break;
    }
    fflush(stdout);
}

/* ---------------------------------------------------------------- */
/* HUD: rectangles and a 3x5 glyph font drawn into the framebuffer */
/* ---------------------------------------------------------------- */

static void fb_rect(image *fb, int x, int y, int w, int h,
                    unsigned char r, unsigned char g, unsigned char b)
{
    int xx, yy;
    for (yy = y; yy < y + h; yy++) {
        if (yy < 0 || yy >= fb->h) continue;
        for (xx = x; xx < x + w; xx++) {
            if (xx < 0 || xx >= fb->w) continue;
            img_put(fb, xx, yy, r, g, b);
        }
    }
}

/* 3x5 glyphs, rows top to bottom, bits 2..0 left to right. */
typedef struct { char ch; unsigned char rows[5]; } glyph_t;
static const glyph_t GLYPHS[] = {
    { '0', { 7, 5, 5, 5, 7 } }, { '1', { 2, 6, 2, 2, 7 } },
    { '2', { 7, 1, 7, 4, 7 } }, { '3', { 7, 1, 7, 1, 7 } },
    { '4', { 5, 5, 7, 1, 1 } }, { '5', { 7, 4, 7, 1, 7 } },
    { '6', { 7, 4, 7, 5, 7 } }, { '7', { 7, 1, 2, 2, 2 } },
    { '8', { 7, 5, 7, 5, 7 } }, { '9', { 7, 5, 7, 1, 7 } },
    { 'A', { 2, 5, 7, 5, 5 } }, { 'D', { 6, 5, 5, 5, 6 } },
    { 'E', { 7, 4, 7, 4, 7 } }, { 'H', { 5, 5, 7, 5, 5 } },
    { 'K', { 5, 5, 6, 5, 5 } }, { 'L', { 4, 4, 4, 4, 7 } },
    { 'P', { 7, 5, 7, 4, 4 } }, { 'S', { 7, 4, 7, 1, 7 } },
    { 'T', { 7, 2, 2, 2, 2 } }, { 'V', { 5, 5, 5, 5, 2 } },
    { 'Y', { 5, 5, 2, 2, 2 } }, { ':', { 0, 2, 0, 2, 0 } },
    { ' ', { 0, 0, 0, 0, 0 } }
};

#define HUD_SCALE 2
#define HUD_ADV (3 * HUD_SCALE + 2)

static void fb_text(image *fb, int x, int y, const char *s,
                    unsigned char r, unsigned char g, unsigned char b)
{
    int cx = x;
    for (; *s; s++) {
        const glyph_t *gl = NULL;
        size_t i;
        int row, col;
        for (i = 0; i < sizeof(GLYPHS) / sizeof(GLYPHS[0]); i++)
            if (GLYPHS[i].ch == *s) { gl = &GLYPHS[i]; break; }
        if (!gl) gl = &GLYPHS[sizeof(GLYPHS) / sizeof(GLYPHS[0]) - 1];
        for (row = 0; row < 5; row++)
            for (col = 0; col < 3; col++)
                if (gl->rows[row] & (4 >> col))
                    fb_rect(fb, cx + col * HUD_SCALE, y + row * HUD_SCALE,
                            HUD_SCALE, HUD_SCALE, r, g, b);
        cx += HUD_ADV;
    }
}

static void draw_hud(image *fb, const game_t *g)
{
    char buf[32];
    unsigned char hr, hg, hb;
    /* bar background */
    fb_rect(fb, 0, VH - 24, VW, 24, 12, 12, 16);
    /* health bar: 200 px wide at full health */
    fb_rect(fb, 16, VH - 17, 204, 10, 60, 60, 60);
    if (g->health > 50)      { hr = 70;  hg = 200; hb = 70; }
    else if (g->health > 25) { hr = 220; hg = 200; hb = 60; }
    else                     { hr = 220; hg = 60;  hb = 50; }
    if (g->health > 0)
        fb_rect(fb, 18, VH - 15, g->health * 2, 6, hr, hg, hb);
    snprintf(buf, sizeof(buf), "HP %d", g->health);
    fb_text(fb, 232, VH - 17, buf, 230, 230, 230);
    /* key indicator: filled gold box with the key, hollow without */
    fb_text(fb, 330, VH - 17, "KEY", 230, 230, 230);
    if (g->has_key)
        fb_rect(fb, 362, VH - 17, 10, 10, 240, 200, 60);
    else {
        fb_rect(fb, 362, VH - 17, 10, 1, 120, 120, 120);
        fb_rect(fb, 362, VH - 8, 10, 1, 120, 120, 120);
        fb_rect(fb, 362, VH - 17, 1, 10, 120, 120, 120);
        fb_rect(fb, 371, VH - 17, 1, 10, 120, 120, 120);
    }
    /* level and deaths */
    snprintf(buf, sizeof(buf), "LV %d", g->level_no);
    fb_text(fb, 420, VH - 17, buf, 230, 230, 230);
    snprintf(buf, sizeof(buf), "DEATHS %d", g->deaths);
    fb_text(fb, 510, VH - 17, buf, 230, 230, 230);
}

/* ---------------------------------------------------------------- */

int main(int argc, char **argv)
{
    wadfile wad;
    level lv;
    scene_t sc;
    game_t g;
    image *fb;
    SDL_Window *win;
    SDL_Renderer *ren;
    SDL_Texture *tex;
    int test_frames = 0;
    int running = 1;
    Uint32 last;
    int frames_done = 0;
    int use_seed = 0;
    uint64_t seed = 0;
    const char *levelpath = NULL;
    int scene_level = -1;
    double acc = 0.0;

    if (argc < 3) {
        fprintf(stderr, "usage: doom_sdl <wad> <level> [--test N]\n");
        fprintf(stderr, "       doom_sdl <wad> --seed N [--test N]\n");
        return 2;
    }
    if (strcmp(argv[2], "--seed") == 0) {
        char *end = NULL;
        if (argc < 4) {
            fprintf(stderr, "doom_sdl: --seed needs a value\n");
            return 2;
        }
        seed = strtoull(argv[3], &end, 0);
        if (end == argv[3] || *end != 0) {
            fprintf(stderr, "doom_sdl: bad seed %s\n", argv[3]);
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
        fprintf(stderr, "doom_sdl: cannot load WAD %s\n", argv[1]);
        return 1;
    }
    g_game = &g;
    if (use_seed) {
        if (game_init_chain(&g, seed, sdl_log_event, NULL) != 0) {
            fprintf(stderr, "doom_sdl: could not generate level 1\n");
            wad_free(&wad);
            return 1;
        }
    } else {
        if (level_load(levelpath, &lv) != 0) { wad_free(&wad); return 1; }
        if (game_init_fixed(&g, &lv, sdl_log_event, NULL) != 0) {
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

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "doom_sdl: SDL_Init failed: %s\n", SDL_GetError());
        img_free(fb);
        scene_free(&sc);
        game_free(&g);
        wad_free(&wad);
        return 1;
    }
    win = SDL_CreateWindow("NanoTensor Doom: Infinite",
                           SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                           VW * 2, VH * 2, 0);
    if (!win) {
        fprintf(stderr, "doom_sdl: no window: %s\n", SDL_GetError());
        SDL_Quit();
        img_free(fb);
        scene_free(&sc);
        game_free(&g);
        wad_free(&wad);
        return 1;
    }
    ren = SDL_CreateRenderer(win, -1, 0);
    if (!ren) {
        fprintf(stderr, "doom_sdl: no renderer: %s\n", SDL_GetError());
        SDL_DestroyWindow(win);
        SDL_Quit();
        img_free(fb);
        scene_free(&sc);
        game_free(&g);
        wad_free(&wad);
        return 1;
    }
    tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB24,
                            SDL_TEXTUREACCESS_STREAMING, VW, VH);
    if (!tex) {
        fprintf(stderr, "doom_sdl: no texture: %s\n", SDL_GetError());
        SDL_DestroyRenderer(ren);
        SDL_DestroyWindow(win);
        SDL_Quit();
        img_free(fb);
        scene_free(&sc);
        game_free(&g);
        wad_free(&wad);
        return 1;
    }

    last = SDL_GetTicks();
    while (running) {
        SDL_Event ev;
        const Uint8 *keys;
        Uint32 now;
        double dt, turn = 0.0, fwd = 0.0, strafe = 0.0, speed;
        int steps = 0;

        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) running = 0;
            if (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_ESCAPE)
                running = 0;
        }
        now = SDL_GetTicks();
        dt = (now - last) / 1000.0;
        last = now;
        if (dt > 0.25) dt = 0.25;
        if (dt < 0) dt = 0;

        keys = SDL_GetKeyboardState(NULL);
        speed = (keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT])
                    ? 5.4 : 3.2;
        if (keys[SDL_SCANCODE_W] || keys[SDL_SCANCODE_UP]) fwd += 1;
        if (keys[SDL_SCANCODE_S] || keys[SDL_SCANCODE_DOWN]) fwd -= 1;
        if (keys[SDL_SCANCODE_A]) strafe -= 1;
        if (keys[SDL_SCANCODE_D]) strafe += 1;
        if (keys[SDL_SCANCODE_LEFT] || keys[SDL_SCANCODE_Q]) turn -= 1;
        if (keys[SDL_SCANCODE_RIGHT] || keys[SDL_SCANCODE_E]) turn += 1;

        if (test_frames > 0) {
            /* scripted motion for the smoke test: two fixed
               ticks per rendered frame, no wall clock input */
            int i;
            turn = 0.6;
            fwd = 1.0;
            speed = 3.2;
            for (i = 0; i < 2; i++) {
                double dx = cos(g.pl.angle), dy = sin(g.pl.angle);
                g.pl.angle += turn * 2.4 * GAME_TICK_DT;
                game_tick(&g, dx * fwd * speed, dy * fwd * speed);
            }
        } else {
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
                fprintf(stderr, "doom_sdl: scene build failed\n");
                SDL_DestroyTexture(tex);
                SDL_DestroyRenderer(ren);
                SDL_DestroyWindow(win);
                SDL_Quit();
                img_free(fb);
                game_free(&g);
                wad_free(&wad);
                return 1;
            }
            scene_level = g.level_no;
        }

        scene_render(&wad, &g.lv, &sc, &g.pl, fb, 66.0);
        draw_hud(fb, &g);
        SDL_UpdateTexture(tex, NULL, fb->rgb, VW * 3);
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, NULL, NULL);
        SDL_RenderPresent(ren);

        frames_done++;
        if (test_frames > 0 && frames_done >= test_frames) running = 0;
        if (test_frames == 0) SDL_Delay(5);
    }

    if (test_frames > 0)
        printf("sdl test ok (%d frames)\n", frames_done);

    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    img_free(fb);
    scene_free(&sc);
    game_free(&g);
    wad_free(&wad);
    return 0;
}
