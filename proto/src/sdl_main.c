/* doom_sdl: interactive front end. Walk the level with the keyboard.
   Usage: doom_sdl <wad> <level> [--test N]

   Keys: W/S or Up/Down = forward/back, A/D = strafe,
         Left/Right arrows or Q/E = turn, Shift = run, Esc = quit.

   --test N runs N frames with a scripted turn and walk (works with
   SDL_VIDEODRIVER=dummy for headless smoke tests), prints
   "sdl test ok" and exits 0. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <SDL.h>
#include "wad.h"
#include "level.h"
#include "engine.h"
#include "img.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define VW 640
#define VH 400

int main(int argc, char **argv)
{
    wadfile wad;
    level lv;
    scene_t sc;
    player_t pl;
    image *fb;
    SDL_Window *win;
    SDL_Renderer *ren;
    SDL_Texture *tex;
    int test_frames = 0;
    int running = 1;
    Uint32 last;
    int frames_done = 0;

    if (argc < 3) {
        fprintf(stderr, "usage: doom_sdl <wad> <level> [--test N]\n");
        return 2;
    }
    if (argc >= 5 && strcmp(argv[3], "--test") == 0)
        test_frames = atoi(argv[4]);

    if (wad_load(argv[1], &wad) != 0) {
        fprintf(stderr, "doom_sdl: cannot load WAD %s\n", argv[1]);
        return 1;
    }
    if (level_load(argv[2], &lv) != 0) return 1;
    if (scene_build(&wad, &lv, &sc) != 0) return 1;

    pl.x = lv.startx;
    pl.y = lv.starty;
    pl.angle = 0.0;

    fb = img_new(VW, VH);
    if (!fb) return 1;

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "doom_sdl: SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    win = SDL_CreateWindow("NanoTensor Doom: Infinite (prototype)",
                           SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                           VW * 2, VH * 2, 0);
    if (!win) {
        fprintf(stderr, "doom_sdl: no window: %s\n", SDL_GetError());
        return 1;
    }
    ren = SDL_CreateRenderer(win, -1, 0);
    if (!ren) {
        fprintf(stderr, "doom_sdl: no renderer: %s\n", SDL_GetError());
        return 1;
    }
    tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB24,
                            SDL_TEXTUREACCESS_STREAMING, VW, VH);
    if (!tex) {
        fprintf(stderr, "doom_sdl: no texture: %s\n", SDL_GetError());
        return 1;
    }

    last = SDL_GetTicks();
    while (running) {
        SDL_Event ev;
        const Uint8 *keys;
        Uint32 now;
        double dt, turn = 0.0, fwd = 0.0, strafe = 0.0, speed;

        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) running = 0;
            if (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_ESCAPE)
                running = 0;
        }
        now = SDL_GetTicks();
        dt = (now - last) / 1000.0;
        last = now;
        if (dt > 0.05) dt = 0.05;
        if (dt <= 0) dt = 0.001;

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
            /* scripted motion for the smoke test */
            turn = 0.6;
            fwd = 1.0;
            speed = 3.2;
        }

        pl.angle += turn * 2.4 * dt;
        if (fwd != 0.0 || strafe != 0.0) {
            double dx = cos(pl.angle), dy = sin(pl.angle);
            double vx = (dx * fwd - dy * strafe) * speed;
            double vy = (dy * fwd + dx * strafe) * speed;
            int sub = 4, i;
            for (i = 0; i < sub; i++)
                player_step(&lv, &pl, vx, vy, dt / sub);
        }

        scene_render(&wad, &lv, &sc, &pl, fb, 66.0);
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
    level_free(&lv);
    wad_free(&wad);
    return 0;
}
