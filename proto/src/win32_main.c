/* win32_main.c: the interactive front end for Windows, and
   the project's primary play target. Pure C on the Win32 API
   only: window creation, keyboard polling and a DIB blit from
   user32 and gdi32, timing from kernel32's performance
   counter. It links nothing else beyond the system C runtime:
   no third-party libraries anywhere in this project.

   The game logic is the shared core (game.c): this file only
   moves input in and frames out, on the same fixed 1/60 s
   accumulator the headless tests use, and prints the same
   canonical event log.

   Usage:
     doom_win.exe <wad> <level> [--test N]
     doom_win.exe <wad> --seed N [--test N]
   With no arguments at all (a double-click in the play
   folder), the WAD is looked for next to the exe, first as
   freedoom2.wad, then as assets/freedoom2.wad, and endless
   mode starts at seed 1337.

   Controls: W/S or Up/Down walk, A/D strafe, Left/Right or
   Q/E turn, Space or F fire, Shift run, Esc quit.

   --test N runs N frames with scripted motion through the
   real loop (window included), prints "win test ok" and
   exits 0. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <windows.h>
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

/* ---------------------------------------------------------------- */
/* Event log: the same canonical lines the headless front end    */
/* prints, so a windowed session and a test run read alike.      */
/* ---------------------------------------------------------------- */

static game_t *g_game;

static void win_log_event(void *ctx, int ev, int a, int b)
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
/* Window                                                          */
/* ---------------------------------------------------------------- */

static int g_running = 1;

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_DESTROY:
        g_running = 0;
        PostQuitMessage(0);
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    default:
        return DefWindowProcA(hwnd, msg, wp, lp);
    }
}

static int key_down(int vk)
{
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

/* Path of the directory the exe lives in, with a trailing
   backslash, or "" when it cannot be determined. */
static void exe_dir(char *out, size_t cap)
{
    char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, path, MAX_PATH);
    char *slash;
    if (n == 0 || n >= MAX_PATH) { out[0] = 0; return; }
    slash = strrchr(path, '\\');
    if (!slash) slash = strrchr(path, '/');
    if (!slash) { out[0] = 0; return; }
    slash[1] = 0;
    strncpy(out, path, cap - 1);
    out[cap - 1] = 0;
}

int main(int argc, char **argv)
{
    wadfile wad;
    level lv;
    scene_t sc;
    game_t g;
    image *fb;
    HWND hwnd;
    WNDCLASSA wc;
    RECT wr;
    BITMAPINFO bmi;
    static unsigned long dib[VW * VH]; /* 32-bit DIB pixels */
    int test_frames = 0;
    int frames_done = 0;
    int use_seed = 0;
    uint64_t seed = 0;
    const char *levelpath = NULL;
    const char *wadpath = NULL;
    char auto_wad[MAX_PATH + 32];
    int scene_level = -1;
    double acc = 0.0;
    LARGE_INTEGER freq, last, now;
    int i;

    auto_wad[0] = 0;
    if (argc < 3) {
        /* Double-click mode: assets relative to the exe. */
        char dir[MAX_PATH + 2];
        exe_dir(dir, sizeof(dir));
        snprintf(auto_wad, sizeof(auto_wad), "%sfreedoom2.wad", dir);
        if (GetFileAttributesA(auto_wad) == INVALID_FILE_ATTRIBUTES) {
            snprintf(auto_wad, sizeof(auto_wad),
                     "%sassets\\freedoom2.wad", dir);
        }
        wadpath = auto_wad;
        use_seed = 1;
        seed = 1337;
        printf("doom_win: no arguments, playing %s at seed 1337\n",
               wadpath);
    } else {
        wadpath = argv[1];
        if (strcmp(argv[2], "--seed") == 0) {
            char *end = NULL;
            if (argc < 4) {
                fprintf(stderr, "doom_win: --seed needs a value\n");
                return 2;
            }
            seed = strtoull(argv[3], &end, 0);
            if (end == argv[3] || *end != 0) {
                fprintf(stderr, "doom_win: bad seed %s\n", argv[3]);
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
    }

    if (wad_load(wadpath, &wad) != 0) {
        fprintf(stderr, "doom_win: cannot load WAD %s\n", wadpath);
        return 1;
    }
    g_game = &g;
    if (use_seed) {
        if (game_init_chain(&g, seed, win_log_event, NULL) != 0) {
            fprintf(stderr, "doom_win: could not generate level 1\n");
            wad_free(&wad);
            return 1;
        }
    } else {
        if (level_load(levelpath, &lv) != 0) { wad_free(&wad); return 1; }
        if (game_init_fixed(&g, &lv, win_log_event, NULL) != 0) {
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

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "NanoTensorDoomInfinite";
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    if (!RegisterClassA(&wc)) {
        fprintf(stderr, "doom_win: RegisterClass failed\n");
        img_free(fb);
        scene_free(&sc);
        game_free(&g);
        wad_free(&wad);
        return 1;
    }
    wr.left = 0;
    wr.top = 0;
    wr.right = VW * 2;
    wr.bottom = VH * 2;
    AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
    hwnd = CreateWindowExA(0, wc.lpszClassName,
                           "NanoTensor Doom: Infinite",
                           WS_OVERLAPPEDWINDOW,
                           CW_USEDEFAULT, CW_USEDEFAULT,
                           wr.right - wr.left, wr.bottom - wr.top,
                           NULL, NULL, wc.hInstance, NULL);
    if (!hwnd) {
        fprintf(stderr, "doom_win: CreateWindow failed\n");
        img_free(fb);
        scene_free(&sc);
        game_free(&g);
        wad_free(&wad);
        return 1;
    }
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = VW;
    bmi.bmiHeader.biHeight = -VH; /* top-down, like the framebuffer */
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&last);
    while (g_running) {
        MSG msg;
        double dt, turn = 0.0, fwd = 0.0, strafe = 0.0, speed;
        int steps = 0;

        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) g_running = 0;
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (!g_running) break;

        QueryPerformanceCounter(&now);
        dt = (double)(now.QuadPart - last.QuadPart) /
             (double)freq.QuadPart;
        last = now;
        if (dt > 0.25) dt = 0.25;
        if (dt < 0) dt = 0;

        speed = key_down(VK_SHIFT) ? 5.4 : 3.2;
        if (key_down('W') || key_down(VK_UP)) fwd += 1;
        if (key_down('S') || key_down(VK_DOWN)) fwd -= 1;
        if (key_down('A')) strafe -= 1;
        if (key_down('D')) strafe += 1;
        if (key_down(VK_LEFT) || key_down('Q')) turn -= 1;
        if (key_down(VK_RIGHT) || key_down('E')) turn += 1;
        if (key_down(VK_ESCAPE)) g_running = 0;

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
            if (key_down(VK_SPACE) || key_down('F')) game_fire(&g);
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
                fprintf(stderr, "doom_win: scene build failed\n");
                DestroyWindow(hwnd);
                img_free(fb);
                game_free(&g);
                wad_free(&wad);
                return 1;
            }
            scene_level = g.level_no;
        }

        scene_render(&wad, &g.lv, &sc, &g.pl, fb, 66.0);
        hud_draw(fb, &g);

        /* framebuffer RGB into the DIB (32-bit, B,G,R,x bytes) */
        for (i = 0; i < VW * VH; i++) {
            dib[i] = ((unsigned long)fb->rgb[3 * i] << 16) |
                     ((unsigned long)fb->rgb[3 * i + 1] << 8) |
                     (unsigned long)fb->rgb[3 * i + 2];
        }
        {
            HDC hdc = GetDC(hwnd);
            if (hdc) {
                StretchDIBits(hdc, 0, 0, VW * 2, VH * 2,
                              0, 0, VW, VH, dib, &bmi,
                              DIB_RGB_COLORS, SRCCOPY);
                ReleaseDC(hwnd, hdc);
            }
        }

        if (test_frames > 0) {
            frames_done++;
            if (frames_done >= test_frames) break;
        } else {
            Sleep(1);
        }
    }

    DestroyWindow(hwnd);
    img_free(fb);
    scene_free(&sc);
    game_free(&g);
    wad_free(&wad);
    if (test_frames > 0) {
        printf("win test ok (%d frames)\n", frames_done);
        return 0;
    }
    return 0;
}
