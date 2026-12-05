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
   drawn from the WAD's ST* lumps (hud.c), face and all. The
   build stamp rides at the top of the screen with the level
   and deaths readouts: game, renderer, sim rate, build. Any
   screenshot names its build.

   Usage:
     doom_win.exe <wad> <level> [--3d|--raycast] [--test N]
     doom_win.exe <wad> --seed N [--3d|--raycast] [--test N]
     Either form also takes [--record <file>]: every tick the
     sim consumes is written to the file as a tick-indexed
     input record (see input.h), replayable tick for tick
     through the headless driver's --replay mode (P3).
   With no arguments at all (a double-click in the play
   folder), the WAD is looked for next to the exe: a WAD the
   player owns and drops there wins over the bundled one
   (DOOM2.WAD, then doom2.wad, then DOOM.WAD, then doom.wad),
   then freedoom2.wad, then assets/freedoom2.wad, and endless
   mode starts at seed 1337. The game only ever reads a
   player-supplied WAD; nothing of it ships with the game.

   SETTINGS: a DoomInfinite.ini next to the exe (see
   settings.h) can carry the seed, the starting renderer,
   the initial mute, an explicit WAD, an input record path,
   and the audio diagnostics switch. It is read once, here at
   startup, before anything else; the command line wins over
   it wherever both speak. With no INI the defaults are the
   shipped behavior, exactly.

   Controls: W/S or Up/Down walk, A/D strafe, Left/Right or
   Q/E turn, Space or F fire, Shift run, Esc quit. Mouse:
   click the window to capture the mouse (cursor hidden and
   confined to the window), then moving it turns the player
   (and pitches the view under the 3D renderer) and the left
   button fires; Esc quits and releases it.

   SOUND (P2): the loaded WAD's music plays per level through
   the sound module (audio.c): the synth renders on its own
   thread into a lock-free ring buffer, this loop only drains
   the ring into waveOut, and the sim never waits on any of
   it. M toggles mute. Effects (pistol, door, pickup) come
   from the WAD's own DS* samples.

   --test N runs N frames with scripted motion through the
   real loop (window included), prints "win test ok" and
   exits 0. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <windows.h>
#include <mmsystem.h>
#include "wad.h"
#include "level.h"
#include "engine.h"
#include "render3d.h"
#include "game.h"
#include "genlib.h"
#include "img.h"
#include "hud.h"
#include "input.h"
#include "audio.h"
#include "settings.h"
#include "menu.h"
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

/* The sound module (P2). Owned by main; the event callback
   below hooks it with the module's atomic-only calls, which
   is the whole of the sim's contact with audio: a track
   request per level, an effect per shot, door and pickup.
   The audio thread does everything else. */
static audio_engine *g_audio = NULL;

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
        audio_request_track(g_audio, a);
        printf("event LEVEL_START level=%d gen=%d w=%d h=%d wall=%s door=%s enemy=%s\n",
               a, b, g->lv.w, g->lv.h, g->lv.wall_tex, g->lv.door_tex,
               g->lv.enemy_sprite);
        break;
    case EV_KEY:
        audio_sfx(g_audio, AUDIO_SFX_GETPOW);
        printf("event KEY level=%d\n", g->level_no); break;
    case EV_DOOR_OPEN:
        audio_sfx(g_audio, AUDIO_SFX_DOOR);
        printf("event DOOR_OPEN level=%d cell=%d,%d\n", g->level_no, a, b); break;
    case EV_HEAL:
        audio_sfx(g_audio, AUDIO_SFX_ITEMUP);
        printf("event HEAL health=%d\n", a); break;
    case EV_DAMAGE:
        g_grimace_frames = 15;
        audio_sfx(g_audio, AUDIO_SFX_ENEMY_ATTACK);
        audio_sfx(g_audio, AUDIO_SFX_PAIN);
        printf("event DAMAGE health=%d armor=%d\n", a, b);
        break;
    case EV_DEATH:
        audio_sfx(g_audio, AUDIO_SFX_DIE);
        printf("event DEATH deaths=%d\n", a); break;
    case EV_LEVEL_COMPLETE:
        audio_sfx(g_audio, AUDIO_SFX_TELEPT);
        printf("event LEVEL_COMPLETE level=%d\n", a); break;
    case EV_GEN_SKIP:
        printf("event GEN_SKIP index=%d verdict=%s\n", a,
               b == -1 ? "PARSE" : b == -2 ? "REVERIFY"
                                           : gen_verify_name(b));
        break;
    case EV_SHOT:
        audio_sfx(g_audio, AUDIO_SFX_PISTOL);
        printf("event SHOT ammo=%d\n", a); break;
    case EV_DRYFIRE:        printf("event DRYFIRE\n"); break;
    case EV_ENEMY_HIT:
        audio_sfx(g_audio, AUDIO_SFX_ENEMY_PAIN);
        printf("event ENEMY_HIT enemy=%d enemy_health=%d\n", a, b); break;
    case EV_ENEMY_DOWN:
        audio_sfx(g_audio, AUDIO_SFX_ENEMY_DIE);
        printf("event ENEMY_DOWN enemy=%d\n", a); break;
    case EV_AMMO_PICKUP:
        audio_sfx(g_audio, AUDIO_SFX_ITEMUP);
        printf("event AMMO_PICKUP ammo=%d\n", a); break;
    case EV_ARMOR_PICKUP:
        audio_sfx(g_audio, AUDIO_SFX_GETPOW);
        printf("event ARMOR_PICKUP armor=%d\n", a); break;
    default: break;
    }
    fflush(stdout);
}

/* ---------------------------------------------------------------- */
/* Window                                                          */
/* ---------------------------------------------------------------- */

static int g_running = 1;

/* 1 once a run has started (the launch menu is up before
   that): the mouse capture in the window procedure engages
   only in the game, never over the menu. */
static int g_in_game = 0;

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

#define MOUSE_SENS 0.0025 /* radians per raw count (kept for the
                             header notes; the conversion itself
                             lives in input.c as INPUT_MOUSE_SENS) */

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
        if (!g_in_game) return 0; /* the menu is keyboard-only */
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
/* The latch is the shared tick-indexed latch of input.c (P3):   */
/* the only input the sim ever sees, and the record every tick   */
/* can be written from. The sampler runs at the BEGINNING of     */
/* the main loop and again at the END of the main loop; each     */
/* sample snapshots the keys (quantized to milli-units) and      */
/* drains the accumulated raw mouse counts into the latch. A     */
/* tick consumes the latch exactly as it stands at the tick      */
/* boundary through input_apply_tick: fire first, then the       */
/* mouse (yaw, and pitch under the 3D renderer), then the        */
/* keyboard turn, then the move, the same order the headless     */
/* scripted driver uses. Mouse counts are consumed by the first  */
/* tick that runs after they were latched, so a burst of motion  */
/* lands on one tick and none is ever applied twice.             */
/* ---------------------------------------------------------------- */

static input_latch_t g_latch;

/* The session input record (--record): every consumed tick,
   written as it is consumed. */
static FILE *g_record_fp = NULL;
static long g_record_tick = 0;

static void sample_input(void)
{
    tick_input_t keys;
    long dx, dy;
    memset(&keys, 0, sizeof(keys));
    keys.speed_m = input_quantize(key_down(VK_SHIFT) ? 5.4 : 3.2);
    if (key_down('W') || key_down(VK_UP)) keys.fwd_m += 1000;
    if (key_down('S') || key_down(VK_DOWN)) keys.fwd_m -= 1000;
    if (key_down('A')) keys.strafe_m -= 1000;
    if (key_down('D')) keys.strafe_m += 1000;
    if (key_down(VK_LEFT) || key_down('Q')) keys.turn_m -= 1000;
    if (key_down(VK_RIGHT) || key_down('E')) keys.turn_m += 1000;
    keys.fire = key_down(VK_SPACE) || key_down('F') || g_mouse_fire;
    dx = g_mouse_dx;
    g_mouse_dx = 0;
    dy = g_mouse_dy;
    g_mouse_dy = 0;
    input_latch_sample(&g_latch, &keys, dx, dy);
    if (key_down(VK_ESCAPE)) g_running = 0;
}

/* Consume one tick from the latch, record it if asked, and
   apply it. The one path every tick in this front end takes,
   live or scripted. */
static void run_tick(game_t *g)
{
    tick_input_t eff = input_latch_consume(&g_latch);
    if (g_record_fp) {
        input_record_tick(g_record_fp, g_record_tick, &eff);
        g_record_tick++;
    }
    input_apply_tick(g, &eff);
}

/* ---------------------------------------------------------------- */
/* Audio output (P2): the producer thread and the waveOut drain.   */
/*                                                                 */
/* The producer thread does nothing but call audio_produce: it   */
/* owns the song parsing and the synth, and renders into the     */
/* module's lock-free ring. This main loop is the consumer:      */
/* whenever a waveOut buffer comes back done, it is refilled     */
/* from the ring with audio_drain (which serves silence rather   */
/* than ever making anyone wait) and written again. If waveOut   */
/* cannot be opened, the game runs silent and nothing else       */
/* changes.                                                      */
/*                                                                 */
/* Buffer sizing is half of the effect-latency budget (the      */
/* other half is the module's lead bound; see audio.h): an      */
/* effect can wait behind at most WBUF_COUNT x WBUF_FRAMES of   */
/* already-queued output. 3 x 1024 frames is about 70 ms; the    */
/* main loop pumps every iteration (about a millisecond), so    */
/* three short buffers stay fed without a deep queue. The first */
/* build shipped 4 x 2048 (about 186 ms) on top of an unbounded */
/* producer lead, and the pistol arrived about a second late.   */
/* ---------------------------------------------------------------- */

#define WBUF_FRAMES 1024
#define WBUF_COUNT 3

static HWAVEOUT g_wo = NULL;
static WAVEHDR g_whdr[WBUF_COUNT];
static short g_wbuf[WBUF_COUNT][WBUF_FRAMES * 2];
static HANDLE g_audio_thread = NULL;
static volatile LONG g_audio_stop = 0;

static DWORD WINAPI audio_thread_proc(LPVOID param)
{
    (void)param;
    while (!g_audio_stop) {
        if (audio_produce(g_audio) == 0)
            Sleep(10); /* at the lead bound: the consumer sets the pace */
    }
    return 0;
}

static void audio_out_start(void)
{
    WAVEFORMATEX wf;
    int i;
    memset(&wf, 0, sizeof(wf));
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = 2;
    wf.nSamplesPerSec = AUDIO_SR;
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = 4;
    wf.nAvgBytesPerSec = AUDIO_SR * 4;
    if (waveOutOpen(&g_wo, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL) !=
        MMSYSERR_NOERROR) {
        g_wo = NULL;
        printf("doom_win: no audio output device; running silent\n");
        return;
    }
    for (i = 0; i < WBUF_COUNT; i++) {
        memset(&g_whdr[i], 0, sizeof(g_whdr[i]));
        g_whdr[i].lpData = (LPSTR)g_wbuf[i];
        g_whdr[i].dwBufferLength = WBUF_FRAMES * 4;
        waveOutPrepareHeader(g_wo, &g_whdr[i], sizeof(g_whdr[i]));
        audio_drain(g_audio, g_wbuf[i], WBUF_FRAMES);
        waveOutWrite(g_wo, &g_whdr[i], sizeof(g_whdr[i]));
    }
    g_audio_stop = 0;
    g_audio_thread = CreateThread(NULL, 0, audio_thread_proc, NULL,
                                  0, NULL);
    if (!g_audio_thread)
        printf("doom_win: audio thread failed to start; running silent\n");
}

/* Refill any finished waveOut buffers from the ring. Called
   once per main-loop iteration; a buffer that is still playing
   is simply left alone. */
static void audio_out_pump(void)
{
    int i;
    if (!g_wo) return;
    for (i = 0; i < WBUF_COUNT; i++) {
        if (g_whdr[i].dwFlags & WHDR_DONE) {
            g_whdr[i].dwFlags &= ~WHDR_DONE;
            audio_drain(g_audio, g_wbuf[i], WBUF_FRAMES);
            waveOutWrite(g_wo, &g_whdr[i], sizeof(g_whdr[i]));
        }
    }
}

static void audio_out_stop(void)
{
    int i;
    if (g_audio_thread) {
        g_audio_stop = 1;
        WaitForSingleObject(g_audio_thread, 2000);
        CloseHandle(g_audio_thread);
        g_audio_thread = NULL;
    }
    if (g_wo) {
        waveOutReset(g_wo);
        for (i = 0; i < WBUF_COUNT; i++)
            waveOutUnprepareHeader(g_wo, &g_whdr[i], sizeof(g_whdr[i]));
        waveOutClose(g_wo);
        g_wo = NULL;
    }
}

/* ---------------------------------------------------------------- */
/* The launch menu phase (the menu round): before any run,   */
/* the window shows menu.c's menu over the loaded WAD's own  */
/* art, with the WAD's title music playing through the same  */
/* audio path the levels use. No tick runs here; the sim     */
/* does not exist yet. Keys are polled with edge detection   */
/* and fed to the menu as discrete events. A configuration   */
/* change writes the difficulty back into DoomInfinite.ini   */
/* at once (settings_save_difficulty) and applies the mute;  */
/* START hands the edited difficulty to main, QUIT leaves.   */
/* Returns 1 when the player quit from the menu.             */
/* ---------------------------------------------------------------- */

static int menu_phase(HWND hwnd, image *fb, const wadfile *wad,
                      menu_t *menu, settings_t *settings,
                      const char *dir)
{
    static const int vks[7] = {
        VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, VK_RETURN, VK_ESCAPE, 'M'
    };
    static const int mkeys[7] = {
        MENU_KEY_UP, MENU_KEY_DOWN, MENU_KEY_LEFT, MENU_KEY_RIGHT,
        MENU_KEY_ENTER, MENU_KEY_ESC, -1 /* M is handled here */
    };
    LARGE_INTEGER freq, last, now;
    double render_acc = 0.0;
    int prev[7];
    int i;
    memset(prev, 0, sizeof(prev));
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&last);
    while (g_running) {
        MSG msg;
        double dt;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) g_running = 0;
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (!g_running) return 1;
        QueryPerformanceCounter(&now);
        dt = (double)(now.QuadPart - last.QuadPart) /
             (double)freq.QuadPart;
        last = now;
        if (dt > 0.25) dt = 0.25;
        if (dt < 0) dt = 0;
        for (i = 0; i < 7; i++) {
            int down = key_down(vks[i]);
            if (down && !prev[i]) {
                if (mkeys[i] < 0) {
                    /* M: the standing mute key; mirror it into
                       the menu's sound toggle */
                    if (g_audio) {
                        audio_set_muted(g_audio,
                                        !audio_muted(g_audio));
                        menu->mute = audio_muted(g_audio);
                        printf("doom_win: sound %s\n",
                               menu->mute ? "muted" : "on");
                    }
                } else {
                    int act = menu_key(menu, mkeys[i]);
                    if (act == MENU_ACT_QUIT) return 1;
                    if (act == MENU_ACT_CHANGED ||
                        act == MENU_ACT_START) {
                        if (menu->dirty) {
                            char path[SETTINGS_PATH_MAX + 32];
                            if (settings->source[0])
                                snprintf(path, sizeof(path), "%s",
                                         settings->source);
                            else
                                snprintf(path, sizeof(path),
                                         "%sDoomInfinite.ini", dir);
                            if (settings_save_difficulty(
                                    path, &menu->diff, menu->preset)) {
                                printf("doom_win: difficulty"
                                       " written to %s\n", path);
                                strncpy(settings->source, path,
                                        SETTINGS_PATH_MAX - 1);
                                settings->source[SETTINGS_PATH_MAX - 1] = 0;
                            }
                            menu->dirty = 0;
                        }
                        if (g_audio)
                            audio_set_muted(g_audio, menu->mute);
                        if (act == MENU_ACT_START) return 0;
                    }
                }
            }
            prev[i] = down;
        }
        audio_out_pump();
        render_acc += dt;
        if (render_acc >= 1.0 / 30.0) {
            HDC hdc;
            render_acc = 0.0;
            menu_draw(menu, fb, wad);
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
        }
        Sleep(1);
    }
    return 1;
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
    const char *recordpath = NULL;
    char *fargv[64];
    int fargc = 0;
    int i;
    settings_t settings;
    char dir[MAX_PATH + 2];

    /* Settings latch first, before any argument is read: the
       INI supplies the defaults the command line then wins
       over, key by key (see settings.h). */
    settings_defaults(&settings);
    exe_dir(dir, sizeof(dir));
    if (settings_load(&settings, dir)) {
        if (settings.created)
            printf("doom_win: no settings file; wrote the defaults to %s\n",
                   settings.source);
        printf("doom_win: settings from %s\n", settings.source);
    }
    if (settings.renderer == SETTINGS_RENDERER_3D) g_use3d = 1;
    if (settings.renderer == SETTINGS_RENDERER_RAYCAST) g_use3d = 0;
    audio_debug_preset(settings.audio_debug);

    /* renderer flags and --record are stripped wherever they
       appear; what remains is the classic positional list */
    for (i = 0; i < argc && fargc < 64; i++) {
        if (strcmp(argv[i], "--3d") == 0) { g_use3d = 1; continue; }
        if (strcmp(argv[i], "--raycast") == 0) { g_use3d = 0; continue; }
        if (strcmp(argv[i], "--record") == 0) {
            if (i + 1 < argc) recordpath = argv[++i];
            continue;
        }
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
        int ni;
        use_seed = 1;
        seed = settings.seed; /* the INI seed; 1337 by default */
        if (settings.wad[0]) {
            /* an explicit WAD from the INI, used as written,
               in place of the folder scan */
            wadpath = settings.wad;
        } else {
            for (ni = 0; names[ni]; ni++) {
                snprintf(auto_wad, sizeof(auto_wad), "%s%s",
                         dir, names[ni]);
                if (GetFileAttributesA(auto_wad) !=
                    INVALID_FILE_ATTRIBUTES)
                    break;
            }
            if (!names[ni])
                /* nothing found: keep the classic default path
                   so the load error below names the expected
                   file */
                snprintf(auto_wad, sizeof(auto_wad),
                         "%sfreedoom2.wad", dir);
            wadpath = auto_wad;
        }
        printf("doom_win: no arguments, playing at seed %llu\n",
               (unsigned long long)seed);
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
    /* The sound module binds to the loaded WAD now, so the
       level 1 track request (fired by game init, below) lands
       on a live engine. No thread yet: the output side starts
       once the window is up. */
    g_audio = audio_init(&wad);
    if (!g_audio)
        printf("doom_win: sound module unavailable; running silent\n");
    if (g_audio && settings.mute)
        audio_set_muted(g_audio, 1); /* the INI's starting mute;
                                        M unmutes in the loop */
    if (hud_art_load(&wad, &g_hudart) != 0)
        printf("doom_win: no ST* status bar art in this WAD;"
               " drawn HUD instead\n");
    g_game = &g;

    /* The framebuffer and the window come first now: the
       launch menu lives in them before any run exists. */
    fb = img_new(VW, VH);
    if (!fb) {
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

    memset(&g_bmi, 0, sizeof(g_bmi));
    g_bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    g_bmi.bmiHeader.biWidth = VW;
    g_bmi.bmiHeader.biHeight = -VH; /* top-down, like the framebuffer */
    g_bmi.bmiHeader.biPlanes = 1;
    g_bmi.bmiHeader.biBitCount = 32;
    g_bmi.bmiHeader.biCompression = BI_RGB;

    /* The audio output starts before the menu does: the menu
       has music, the WAD's title track, requested below and
       played through the same ring the levels use. */
    if (g_audio) audio_out_start();

    /* THE LAUNCH MENU (the menu round): interactive launches
       open on it; the --test smoke path starts its run
       directly, as it always has. Quitting from the menu
       starts nothing. */
    if (test_frames == 0) {
        menu_t menu;
        menu_init(&menu, &wad, &settings.diff,
                  settings.diff_preset, settings.mute);
        if (g_audio) audio_request_title(g_audio);
        printf("doom_win: launch menu: Up/Down choose, Enter"
               " select, Esc backs out\n");
        if (menu_phase(hwnd, fb, &wad, &menu, &settings, dir)) {
            menu_free(&menu);
            audio_out_stop();
            DestroyWindow(hwnd);
            img_free(fb);
            audio_shutdown(g_audio);
            g_audio = NULL;
            hud_art_free(&g_hudart);
            wad_free(&wad);
            return 0;
        }
        settings.diff = menu.diff;
        settings.diff_preset = menu.preset;
        menu_free(&menu);
    }
    g_in_game = 1;

    if (use_seed) {
        if (game_init_chain_d(&g, seed, &settings.diff,
                              win_log_event, NULL) != 0) {
            fprintf(stderr, "doom_win: could not generate level 1\n");
            img_free(fb);
            hud_art_free(&g_hudart);
            wad_free(&wad);
            return 1;
        }
    } else {
        if (level_load(levelpath, &lv) != 0) {
            img_free(fb);
            hud_art_free(&g_hudart);
            wad_free(&wad);
            return 1;
        }
        if (game_init_fixed_d(&g, &lv, &settings.diff,
                              win_log_event, NULL) != 0) {
            level_free(&lv);
            img_free(fb);
            hud_art_free(&g_hudart);
            wad_free(&wad);
            return 1;
        }
        level_free(&lv);
    }
    /* The run's log header names its difficulty: the four
       parameters the run is generated and played under (the
       ramp applies per level, computed from these). */
    printf("doom_win: difficulty %s dmg=%.10g den=%.10g"
           " pick=%.10g ramp=%.10g\n",
           difficulty_preset_name(settings.diff_preset),
           g.diff.enemy_damage_scale,
           g.diff.enemy_density_scale,
           g.diff.pickup_scale, g.diff.ramp_per_level);
    if (scene_build(&wad, &g.lv, &sc) != 0) {
        game_free(&g);
        img_free(fb);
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

    if (!recordpath && settings.record[0])
        recordpath = settings.record; /* the INI's record path;
                                         --record already won */
    if (recordpath) {
        g_record_fp = fopen(recordpath, "w");
        if (!g_record_fp) {
            fprintf(stderr, "doom_win: cannot open record file %s\n",
                    recordpath);
        } else if (input_record_header_d(g_record_fp, use_seed,
                                         seed, levelpath,
                                         &g.diff) != 0) {
            fprintf(stderr, "doom_win: cannot write record header\n");
            fclose(g_record_fp);
            g_record_fp = NULL;
        } else {
            printf("doom_win: recording input to %s\n", recordpath);
        }
    }
    printf("doom_win: click the game window to capture the mouse;"
           " Esc quits\n");
    if (g_audio)
        printf("doom_win: sound %s (M %s); music and effects"
               " come from the loaded WAD\n",
               audio_muted(g_audio) ? "muted" : "on",
               audio_muted(g_audio) ? "unmutes" : "mutes");

    input_latch_reset(&g_latch);
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&last);
    {
        int m_prev = 0;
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
            /* the mute key, edge-triggered, front-end state
               only: the sim never hears about it */
            {
                int m_now = key_down('M');
                if (m_now && !m_prev && g_audio) {
                    audio_set_muted(g_audio, !audio_muted(g_audio));
                    printf("doom_win: sound %s\n",
                           audio_muted(g_audio) ? "muted" : "on");
                }
                m_prev = m_now;
            }
            /* fixed-step accumulator at 256 TPS: the sim only
               ever sees whole ticks of latched input */
            acc += dt;
            while (acc >= GAME_TICK_DT && ticks < 256) {
                run_tick(&g);
                acc -= GAME_TICK_DT;
                ticks++;
            }
            if (ticks == 256) acc = 0.0; /* drop time, never spiral */
            /* sample again at the END of the loop: input that
               arrived while the sim ran is latched now and
               consumed by the next ticks */
            sample_input();
            mouse_clip(hwnd);
            /* finished waveOut buffers are refilled from the
               audio ring; this never waits (see audio.h) */
            audio_out_pump();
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
    } /* m_prev scope */

    audio_out_stop();
    if (g_record_fp) {
        fclose(g_record_fp);
        g_record_fp = NULL;
        printf("doom_win: input record closed, %ld ticks\n",
               g_record_tick);
    }
    mouse_release(); /* no-op unless the mouse is captured */
    DestroyWindow(hwnd);
    img_free(fb);
    scene3d_free(g_sc3);
    scene_free(&sc);
    game_free(&g);
    audio_shutdown(g_audio);
    g_audio = NULL;
    hud_art_free(&g_hudart);
    wad_free(&wad);
    if (test_frames > 0) {
        printf("win test ok (%d frames)\n", frames_done);
        return 0;
    }
    return 0;
}
