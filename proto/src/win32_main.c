/* win32_main.c: the interactive front end for Windows, and
   the project's primary play target. Pure C on the Win32 API
   only: window creation, keyboard polling and a DIB blit from
   user32 and gdi32, timing from kernel32's performance
   counter. It links nothing else beyond the system C runtime:
   no third-party libraries anywhere in this project.

   The game logic is the shared core (game.c). This file only
   moves input in and frames out, and prints the same
   canonical event log as the headless front end.

   THE LOOP (the Timing Handshake pattern, JD's spec): the
   simulation runs at a fixed 256 ticks per second
   (GAME_TICK_RATE). Input is sampled at the BEGINNING of the
   main loop and again at the END of the main loop, and
   latched; the sim consumes only the latch, at tick
   boundaries, so what a tick sees never depends on when the
   OS delivered the input. Rendering runs on its own clock at
   30 frames per second and samples the latest committed sim
   state; rendering never feeds back into the sim. JD's
   reasoning, in his terms: input sampled at 256 makes 30
   frames feel like 60.

   THE RENDERER: the true-3D polygon renderer (render3d.c)
   is the default; the DDA raycaster (engine.c) stays
   selectable with --raycast for A/B comparison, and takes
   over for any level whose 3D scene cannot be built.
   --3d forces the default explicitly. Under the 3D
   renderer the mouse also pitches the view; the pitch is
   presentation only (player_t.pitch), the sim and the shot
   stay in the plane, exactly as the headless pitch command
   treats it.

   THE STATUS BAR: the bottom strip is Doom's own status bar
   drawn from the WAD's ST* lumps (hud.c), face and all, and
   it carries the build stamp along its bottom edge: game,
   renderer, sim rate, build. Any screenshot names its build.

   Usage:
     doom_win.exe <wad> <level> [--3d|--raycast] [--test N]
     doom_win.exe <wad> --seed N [--3d|--raycast] [--test N]
   With no arguments at all (a double-click in the play
   folder), the WAD is looked for next to the exe: a WAD the
   player owns and drops there wins over the bundled one
   (DOOM2.WAD, then doom2.wad, then DOOM.WAD, then doom.wad),
   then freedoom2.wad, then assets/freedoom2.wad, and endless
   mode starts at seed 1337. The game only ever reads a
   player-supplied WAD; nothing of it ships with the game.

   Controls: W/S or Up/Down walk, A/D strafe, Left/Right or
   Q/E turn, Space or F fire, Shift run, Esc quit. Mouse:
   click the window to capture the mouse (cursor hidden and
   confined to the window), then moving it turns the player
   (and pitches the view under the 3D renderer) and the left
   button fires; Esc quits and releases it.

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
#include "render3d.h"
#include "game.h"
#include "genlib.h"
#include "img.h"
#include "hud.h"
#include "build_stamp.h"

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

/* Frames of "LEVEL N" banner still to show. Set by the event
   callback on EV_LEVEL_START, counted down once per rendered
   frame in the main loop (60 frames: two seconds at the
   30 fps render rate). Presentation only: the headless logs
   never see it. */
static int g_banner_frames = 0;

/* Rendered frames of damage grimace left for the status bar
   face. Set on EV_DAMAGE, counted down per rendered frame
   (15 frames: half a second at 30 fps). Presentation only. */
static int g_grimace_frames = 0;

static void win_log_event(void *ctx, int ev, int a, int b)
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
/* Window                                                          */
/* ---------------------------------------------------------------- */

static int g_running = 1;

/* ---------------------------------------------------------------- */
/* Mouse look (raw input)                                          */
/*                                                                 */
/* The mouse is read through the raw input API, so the counts  */
/* are relative hardware deltas, free of pointer acceleration  */
/* and ballistics. The mouse only looks while captured: a      */
/* click in the window captures it (cursor hidden, confined    */
/* to the client area) and later clicks fire; Esc quits,       */
/* which releases the capture. The accumulated counts are      */
/* drained into the input latch by the sampler and consumed    */
/* at a tick boundary: the game core never sees the mouse.     */
/* ---------------------------------------------------------------- */

#define MOUSE_SENS 0.0025 /* radians per raw count, yaw and pitch */

static int g_captured = 0;   /* mouse captured for looking */
static long g_mouse_dx = 0;  /* raw counts since the last sample */
static long g_mouse_dy = 0;
static int g_mouse_fire = 0; /* left button held while captured */

/* Keep the cursor confined to the client area while captured.
   Called the moment capture engages, on every frame, and from
   the window procedure whenever the window moves, resizes or
   regains focus, so the clip can never go stale: a clip that
   only lands a frame later, or one that survives a drag of
   the window frame, leaves the cursor free on the desktop
   while the game believes it is captured. */
static void mouse_clip(HWND hwnd)
{
    RECT rc;
    POINT tl, br;
    if (!g_captured) return;
    GetClientRect(hwnd, &rc);
    if (rc.right <= rc.left || rc.bottom <= rc.top)
        return; /* minimized: no area to confine to */
    tl.x = rc.left;
    tl.y = rc.top;
    br.x = rc.right;
    br.y = rc.bottom;
    ClientToScreen(hwnd, &tl);
    ClientToScreen(hwnd, &br);
    rc.left = tl.x;
    rc.top = tl.y;
    rc.right = br.x;
    rc.bottom = br.y;
    ClipCursor(&rc);
}

static void mouse_capture(HWND hwnd)
{
    if (g_captured) return;
    SetCapture(hwnd);
    ShowCursor(FALSE);
    g_captured = 1;
    mouse_clip(hwnd); /* confine NOW, not next frame */
}

static void mouse_release(void)
{
    if (!g_captured) return;
    g_captured = 0;
    g_mouse_fire = 0;
    ClipCursor(NULL);
    ReleaseCapture();
    ShowCursor(TRUE);
}

/* ---------------------------------------------------------------- */
/* Frame presentation                                              */
/*                                                                 */
/* The last rendered frame lives at file scope so WM_PAINT can   */
/* redraw it (a window uncovered, a maximize, the modal drag     */
/* loop) without the game loop running. Every blit derives its   */
/* destination from the CURRENT client rect: the framebuffer is  */
/* scaled to fit, aspect preserved, centered, and the rest of    */
/* the client area is painted solid black first.                 */
/*                                                                 */
/* THE FLICKER FIX (Dec 4 2026, the comfort gate): the fill and  */
/* the stretch used to go straight to the window DC, in an       */
/* unthrottled loop. The black fill and the frame are two        */
/* separate paints; the display can catch the black in between,  */
/* and at loop rate that is a full-screen strobe (JD hit it      */
/* with an id WAD: real physical discomfort). The frame is now   */
/* composed in an off-screen back buffer (fill, then stretch)    */
/* and presented with ONE BitBlt, so no intermediate state       */
/* ever reaches the glass, and the main loop presents at the     */
/* 30 fps render rate instead of as fast as it can spin. The     */
/* back buffer is sized to the client area and rebuilt when      */
/* that changes. If it cannot be created, the direct path is     */
/* used as a fallback.                                           */
/* ---------------------------------------------------------------- */

static unsigned long g_dib[VW * VH]; /* 32-bit DIB pixels */
static BITMAPINFO g_bmi;
static int g_have_frame = 0;

static HDC g_memdc = NULL;
static HBITMAP g_membmp = NULL;
static HBITMAP g_memold = NULL;
static int g_memw = 0, g_memh = 0;

static void backbuffer_free(void)
{
    if (g_memdc) {
        if (g_memold) SelectObject(g_memdc, g_memold);
        if (g_membmp) DeleteObject(g_membmp);
        DeleteDC(g_memdc);
        g_memdc = NULL;
        g_membmp = NULL;
        g_memold = NULL;
        g_memw = 0;
        g_memh = 0;
    }
}

static HDC backbuffer_get(HWND hwnd, int w, int h)
{
    HDC scr;
    if (g_memdc && g_memw == w && g_memh == h) return g_memdc;
    backbuffer_free();
    scr = GetDC(hwnd);
    if (!scr) return NULL;
    g_memdc = CreateCompatibleDC(scr);
    if (g_memdc) {
        g_membmp = CreateCompatibleBitmap(scr, w, h);
        if (g_membmp) {
            g_memold = (HBITMAP)SelectObject(g_memdc, g_membmp);
            g_memw = w;
            g_memh = h;
        } else {
            DeleteDC(g_memdc);
            g_memdc = NULL;
        }
    }
    ReleaseDC(hwnd, scr);
    return g_memdc;
}

static void blit_frame(HWND hwnd, HDC hdc)
{
    RECT rc;
    int cw, ch, dw, dh, dx, dy;
    double scale;
    HDC mem;
    if (!g_have_frame) return;
    GetClientRect(hwnd, &rc);
    cw = rc.right - rc.left;
    ch = rc.bottom - rc.top;
    if (cw <= 0 || ch <= 0) return;
    scale = (double)cw / VW;
    if ((double)ch / VH < scale) scale = (double)ch / VH;
    dw = (int)(VW * scale);
    dh = (int)(VH * scale);
    if (dw <= 0 || dh <= 0) return;
    dx = (cw - dw) / 2;
    dy = (ch - dh) / 2;
    mem = backbuffer_get(hwnd, cw, ch);
    if (mem) {
        /* compose off-screen, present once */
        FillRect(mem, &rc, (HBRUSH)GetStockObject(BLACK_BRUSH));
        SetStretchBltMode(mem, COLORONCOLOR);
        StretchDIBits(mem, dx, dy, dw, dh,
                      0, 0, VW, VH, g_dib, &g_bmi,
                      DIB_RGB_COLORS, SRCCOPY);
        BitBlt(hdc, 0, 0, cw, ch, mem, 0, 0, SRCCOPY);
    } else {
        FillRect(hdc, &rc, (HBRUSH)GetStockObject(BLACK_BRUSH));
        SetStretchBltMode(hdc, COLORONCOLOR);
        StretchDIBits(hdc, dx, dy, dw, dh,
                      0, 0, VW, VH, g_dib, &g_bmi,
                      DIB_RGB_COLORS, SRCCOPY);
    }
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        if (hdc) {
            blit_frame(hwnd, hdc);
            EndPaint(hwnd, &ps);
        }
        return 0;
    }
    case WM_SIZE:
        /* The new client area is painted from the last frame,
           letterboxed to fit, and a captured cursor is
           re-confined to the new rect at once. This also runs
           inside the modal size/move loop, while the game loop
           is stalled, which is exactly when the clip used to
           go stale. */
        if (g_captured) mouse_clip(hwnd);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_MOVE:
        if (g_captured) mouse_clip(hwnd);
        return 0;
    case WM_SETFOCUS:
        if (g_captured) mouse_clip(hwnd);
        return 0;
    case WM_KILLFOCUS:
        /* Focus is gone (alt-tab, another app): hand the mouse
           back whole, clip and capture both. */
        if (g_captured) mouse_release();
        return 0;
    case WM_ENTERSIZEMOVE:
    case WM_EXITSIZEMOVE:
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_INPUT: {
        BYTE buf[sizeof(RAWINPUT)];
        UINT size = sizeof(buf);
        if (GetRawInputData((HRAWINPUT)lp, RID_INPUT, buf, &size,
                            sizeof(RAWINPUTHEADER)) != (UINT)-1) {
            RAWINPUT *raw = (RAWINPUT *)buf;
            if (raw->header.dwType == RIM_TYPEMOUSE &&
                !(raw->data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) &&
                g_captured) {
                g_mouse_dx += raw->data.mouse.lLastX;
                g_mouse_dy += raw->data.mouse.lLastY;
            }
        }
        return 0;
    }
    case WM_LBUTTONDOWN:
        if (!g_captured)
            mouse_capture(hwnd); /* the capturing click does not fire */
        else
            g_mouse_fire = 1;
        return 0;
    case WM_LBUTTONUP:
        g_mouse_fire = 0;
        return 0;
    case WM_CAPTURECHANGED:
        /* Capture was taken from us (alt-tab, another window):
           put the cursor back the way we found it. */
        if (g_captured) {
            g_captured = 0;
            g_mouse_fire = 0;
            ClipCursor(NULL);
            ShowCursor(TRUE);
        }
        return 0;
    case WM_DESTROY:
        if (g_captured) {
            ClipCursor(NULL);
            ShowCursor(TRUE);
            g_captured = 0;
        }
        backbuffer_free();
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

/* ---------------------------------------------------------------- */
/* The input latch and the sim step                                */
/*                                                                 */
/* The latch is the only input the sim ever sees. The sampler  */
/* runs at the BEGINNING of the main loop and again at the END   */
/* of the main loop; each sample snapshots the keys and drains */
/* the accumulated raw mouse counts into the latch. A tick     */
/* consumes the latch exactly as it stands at the tick         */
/* boundary: fire first, then the mouse (yaw, and pitch under  */
/* the 3D renderer), then the keyboard turn, then the move,    */
/* the same order the headless scripted driver uses. Mouse     */
/* counts are consumed by the first tick that runs after they  */
/* were latched, so a burst of motion lands on one tick and    */
/* none is ever applied twice.                                 */
/* ---------------------------------------------------------------- */

typedef struct {
    double fwd, strafe, turn, speed;
    int fire;
    long mouse_dx, mouse_dy;
} input_t;

static input_t g_latch;

static void sample_input(input_t *in)
{
    in->fwd = 0.0;
    in->strafe = 0.0;
    in->turn = 0.0;
    in->speed = key_down(VK_SHIFT) ? 5.4 : 3.2;
    if (key_down('W') || key_down(VK_UP)) in->fwd += 1;
    if (key_down('S') || key_down(VK_DOWN)) in->fwd -= 1;
    if (key_down('A')) in->strafe -= 1;
    if (key_down('D')) in->strafe += 1;
    if (key_down(VK_LEFT) || key_down('Q')) in->turn -= 1;
    if (key_down(VK_RIGHT) || key_down('E')) in->turn += 1;
    in->fire = key_down(VK_SPACE) || key_down('F') || g_mouse_fire;
    in->mouse_dx += g_mouse_dx;
    g_mouse_dx = 0;
    in->mouse_dy += g_mouse_dy;
    g_mouse_dy = 0;
    if (key_down(VK_ESCAPE)) g_running = 0;
}

static void sim_tick_latched(game_t *g, input_t *in)
{
    double dx, dy, vx, vy;
    if (in->fire) game_fire(g);
    if (in->mouse_dx != 0 || in->mouse_dy != 0) {
        g->pl.angle += (double)in->mouse_dx * MOUSE_SENS;
        g->pl.pitch -= (double)in->mouse_dy * MOUSE_SENS;
        if (g->pl.pitch > 1.35) g->pl.pitch = 1.35;
        if (g->pl.pitch < -1.35) g->pl.pitch = -1.35;
        in->mouse_dx = 0;
        in->mouse_dy = 0;
    }
    g->pl.angle += in->turn * 2.4 * GAME_TICK_DT;
    dx = cos(g->pl.angle);
    dy = sin(g->pl.angle);
    vx = (dx * in->fwd - dy * in->strafe) * in->speed;
    vy = (dy * in->fwd + dx * in->strafe) * in->speed;
    game_tick(g, vx, vy);
}

/* ---------------------------------------------------------------- */
/* Rendering: one frame from the latest committed sim state.     */
/* The renderer choice is per level: the 3D scene for the      */
/* level is rebuilt alongside the raycaster scene, and the     */
/* raycaster takes any level the 3D build cannot serve. The    */
/* stamp is composed per frame so it always names the          */
/* renderer actually on screen.                                */
/* ---------------------------------------------------------------- */

static int g_use3d = 1;         /* requested renderer */
static scene3d *g_sc3 = NULL;   /* 3D scene for the level */
static hud_art_t g_hudart;      /* the status bar art */
static unsigned long g_anim = 0; /* rendered frames, face clock */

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
        double focal = (VH / 2.0) / tan(fov_y / 2.0);
        int aim_y = VH / 2 + (int)(focal * tan(g->pl.pitch));
        cam.px = g->pl.x;
        cam.py = 0.5;
        cam.pz = g->pl.y;
        cam.yaw = g->pl.angle;
        cam.pitch = g->pl.pitch;
        cam.fov_y = fov_y;
        render3d(g_sc3, &cam, fb);
        scene_draw_weapon_at(wad, sc, fb, g->shot_flash > 0,
                             aim_y, ybase);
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
    int test_frames = 0;
    int frames_done = 0;
    int use_seed = 0;
    uint64_t seed = 0;
    const char *levelpath = NULL;
    const char *wadpath = NULL;
    char auto_wad[MAX_PATH + 32];
    int scene_level = -1;
    double acc = 0.0, render_acc = 0.0;
    LARGE_INTEGER freq, last, now;
    char *fargv[64];
    int fargc = 0;
    int i;

    /* renderer flags are stripped wherever they appear; what
       remains is the classic positional argument list */
    for (i = 0; i < argc && fargc < 64; i++) {
        if (strcmp(argv[i], "--3d") == 0) { g_use3d = 1; continue; }
        if (strcmp(argv[i], "--raycast") == 0) { g_use3d = 0; continue; }
        fargv[fargc++] = argv[i];
    }
    argc = fargc;
    argv = fargv;

    auto_wad[0] = 0;
    if (argc < 3) {
        /* Double-click mode: assets relative to the exe. A WAD
           the player owns and drops next to the exe wins over
           the bundled Freedoom: DOOM2.WAD first (the bundled
           art mirrors the Doom II lump names, so an owned
           Doom II WAD is the drop-in match), then a Doom 1
           DOOM.WAD (a few Doom II lumps are missing there;
           scene_build names what it cannot find and falls
           back, it does not crash), then Freedoom itself. The
           game only reads the file; nothing of it ships with
           the game. */
        static const char *names[] = {
            "DOOM2.WAD", "doom2.wad", "DOOM.WAD", "doom.wad",
            "freedoom2.wad", "assets\\freedoom2.wad", NULL
        };
        char dir[MAX_PATH + 2];
        int ni;
        exe_dir(dir, sizeof(dir));
        for (ni = 0; names[ni]; ni++) {
            snprintf(auto_wad, sizeof(auto_wad), "%s%s", dir, names[ni]);
            if (GetFileAttributesA(auto_wad) != INVALID_FILE_ATTRIBUTES)
                break;
        }
        if (!names[ni])
            /* nothing found: keep the classic default path so
               the load error below names the expected file */
            snprintf(auto_wad, sizeof(auto_wad), "%sfreedoom2.wad", dir);
        wadpath = auto_wad;
        use_seed = 1;
        seed = 1337;
        printf("doom_win: no arguments, playing at seed 1337\n");
        printf("doom_win: WAD: %s\n", wadpath);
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
    if (hud_art_load(&wad, &g_hudart) != 0)
        printf("doom_win: no ST* status bar art in this WAD;"
               " drawn HUD instead\n");
    g_game = &g;
    if (use_seed) {
        if (game_init_chain(&g, seed, win_log_event, NULL) != 0) {
            fprintf(stderr, "doom_win: could not generate level 1\n");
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
        if (game_init_fixed(&g, &lv, win_log_event, NULL) != 0) {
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
            printf("doom_win: 3D scene unavailable for level %d;"
                   " raycaster for this level\n", g.level_no);
    }
    printf("doom_win: renderer: %s, sim %d TPS, frames 30 fps\n",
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

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "NanoTensorDoomInfinite";
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    if (!RegisterClassA(&wc)) {
        fprintf(stderr, "doom_win: RegisterClass failed\n");
        img_free(fb);
        scene3d_free(g_sc3);
        scene_free(&sc);
        game_free(&g);
        hud_art_free(&g_hudart);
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
        scene3d_free(g_sc3);
        scene_free(&sc);
        game_free(&g);
        hud_art_free(&g_hudart);
        wad_free(&wad);
        return 1;
    }
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    /* Raw mouse input, delivered to this window even while it
       holds the capture (see the mouse look notes above). */
    {
        RAWINPUTDEVICE rid;
        rid.usUsagePage = 0x01; /* generic desktop controls */
        rid.usUsage = 0x02;     /* mouse */
        rid.dwFlags = RIDEV_INPUTSINK;
        rid.hwndTarget = hwnd;
        if (!RegisterRawInputDevices(&rid, 1, sizeof(rid)))
            fprintf(stderr, "doom_win: raw mouse input unavailable\n");
    }
    printf("doom_win: click the game window to capture the mouse;"
           " Esc quits\n");

    memset(&g_bmi, 0, sizeof(g_bmi));
    g_bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    g_bmi.bmiHeader.biWidth = VW;
    g_bmi.bmiHeader.biHeight = -VH; /* top-down, like the framebuffer */
    g_bmi.bmiHeader.biPlanes = 1;
    g_bmi.bmiHeader.biBitCount = 32;
    g_bmi.bmiHeader.biCompression = BI_RGB;

    memset(&g_latch, 0, sizeof(g_latch));
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&last);
    while (g_running) {
        MSG msg;
        double dt;
        int ticks = 0;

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

        if (test_frames > 0) {
            /* scripted motion for the smoke test: a fixed
               latch (turn, walk, no fire) and exactly eight
               ticks per rendered frame, no wall clock input.
               Eight ticks at 256 TPS cover about the ground
               the old two ticks at 60 TPS did. */
            int n;
            memset(&g_latch, 0, sizeof(g_latch));
            g_latch.turn = 0.6;
            g_latch.fwd = 1.0;
            g_latch.speed = 3.2;
            for (n = 0; n < 8; n++)
                sim_tick_latched(&g, &g_latch);
        } else {
            /* sample at the BEGINNING of the loop */
            sample_input(&g_latch);
            /* fixed-step accumulator at 256 TPS: the sim only
               ever sees whole ticks of latched input */
            acc += dt;
            while (acc >= GAME_TICK_DT && ticks < 256) {
                sim_tick_latched(&g, &g_latch);
                acc -= GAME_TICK_DT;
                ticks++;
            }
            if (ticks == 256) acc = 0.0; /* drop time, never spiral */
            /* sample again at the END of the loop: input that
               arrived while the sim ran is latched now and
               consumed by the next ticks */
            sample_input(&g_latch);
            mouse_clip(hwnd);
        }

        /* a chained level brings new art with it */
        if (g.level_no != scene_level) {
            scene_free(&sc);
            scene3d_free(g_sc3);
            g_sc3 = NULL;
            if (scene_build(&wad, &g.lv, &sc) != 0) {
                fprintf(stderr, "doom_win: scene build failed\n");
                DestroyWindow(hwnd);
                img_free(fb);
                game_free(&g);
                hud_art_free(&g_hudart);
                wad_free(&wad);
                return 1;
            }
            scene_level = g.level_no;
            if (g_use3d) {
                g_sc3 = scene3d_build(&g.lv, &wad);
                if (!g_sc3 || !scene3d_has_walls(g_sc3))
                    printf("doom_win: 3D scene unavailable for level %d;"
                           " raycaster for this level\n", g.level_no);
            }
        }

        /* render at 30 fps on its own clock (every iteration
           in test mode), from the latest committed sim state */
        render_acc += dt;
        if (test_frames > 0 || render_acc >= 1.0 / 30.0) {
            HDC hdc;
            if (render_acc > 2.0 / 30.0)
                render_acc = 0.0; /* never chase a stall */
            else
                render_acc -= 1.0 / 30.0;
            render_frame(&g, &wad, &sc, fb);
            if (g_banner_frames > 0) g_banner_frames--;
            if (g_grimace_frames > 0) g_grimace_frames--;
            g_anim++;

            /* framebuffer RGB into the DIB (32-bit, B,G,R,x) */
            for (i = 0; i < VW * VH; i++) {
                g_dib[i] = ((unsigned long)fb->rgb[3 * i] << 16) |
                           ((unsigned long)fb->rgb[3 * i + 1] << 8) |
                           (unsigned long)fb->rgb[3 * i + 2];
            }
            g_have_frame = 1;
            hdc = GetDC(hwnd);
            if (hdc) {
                blit_frame(hwnd, hdc);
                ReleaseDC(hwnd, hdc);
            }
            if (test_frames > 0) {
                frames_done++;
                if (frames_done >= test_frames) break;
            }
        }

        if (test_frames <= 0) Sleep(1);
    }

    mouse_release(); /* no-op unless the mouse is captured */
    DestroyWindow(hwnd);
    img_free(fb);
    scene3d_free(g_sc3);
    scene_free(&sc);
    game_free(&g);
    hud_art_free(&g_hudart);
    wad_free(&wad);
    if (test_frames > 0) {
        printf("win test ok (%d frames)\n", frames_done);
        return 0;
    }
    return 0;
}
