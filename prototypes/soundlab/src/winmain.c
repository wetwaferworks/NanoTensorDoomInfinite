/* winmain.c - DoomSound-Proto: renders a Freedoom music lump through
   the soundlab OPL synth and plays it, looping, through waveOut.
   usage: DoomSound-Proto.exe [wadpath] [lump]
   Defaults: freedoom2.wad beside the exe (or in the cwd), D_RUNNIN.
   Esc or closing the window stops playback. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <stdio.h>
#include <string.h>
#include "song.h"
#include "genmidi.h"
#include "opl.h"

/* from musrender.c */
int soundlab_load_song(const char *wadpath, const char *lumpname,
                       song *out, gm_bank *bank, char *err, int errsz);

static HWAVEOUT g_wo = NULL;
static WAVEHDR g_hdr;
static short *g_pcm = NULL;

static LRESULT CALLBACK wnd_proc(HWND hw, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) { DestroyWindow(hw); return 0; }
        break;
    }
    return DefWindowProcA(hw, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE prev, LPSTR cmd, int show)
{
    char wadpath[MAX_PATH] = "freedoom2.wad";
    char lump[64] = "D_RUNNIN";
    char err[256];
    song s;
    gm_bank bank;
    opl_result r;
    WNDCLASSA wc;
    HWND hw;
    MSG msg;
    WAVEFORMATEX wf;
    char title[256];
    int argc = 0;
    char *argv[8];
    char *p = cmd;
    (void)prev;

    /* crude command line split (paths with spaces not supported) */
    while (*p && argc < 8) {
        while (*p == ' ') p++;
        if (!*p) break;
        argv[argc++] = p;
        while (*p && *p != ' ') p++;
        if (*p) *p++ = 0;
    }
    if (argc >= 1) {
        strncpy(wadpath, argv[0], MAX_PATH - 1);
        wadpath[MAX_PATH - 1] = 0;
    } else {
        /* default: freedoom2.wad beside the exe */
        char dir[MAX_PATH];
        if (GetModuleFileNameA(NULL, dir, MAX_PATH)) {
            char *slash = strrchr(dir, '\\');
            if (slash) {
                slash[1] = 0;
                strncat(dir, "freedoom2.wad", MAX_PATH - strlen(dir) - 1);
                strncpy(wadpath, dir, MAX_PATH - 1);
                wadpath[MAX_PATH - 1] = 0;
            }
        }
    }
    if (argc >= 2) {
        strncpy(lump, argv[1], sizeof lump - 1);
        lump[sizeof lump - 1] = 0;
    }

    if (soundlab_load_song(wadpath, lump, &s, &bank, err, sizeof err) != 0) {
        MessageBoxA(NULL, err, "DoomSound-Proto", MB_OK | MB_ICONERROR);
        return 1;
    }
    if (opl_render(&s, &bank, 44100, &r, err, sizeof err) != 0) {
        MessageBoxA(NULL, err, "DoomSound-Proto", MB_OK | MB_ICONERROR);
        return 1;
    }
    song_free(&s);
    g_pcm = r.pcm; /* ownership */

    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hi;
    wc.lpszClassName = "DoomSoundProto";
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassA(&wc);
    snprintf(title, sizeof title,
             "DoomSound-Proto - %s (Freedoom, GENMIDI/OPL synth) - Esc quits",
             lump);
    hw = CreateWindowA("DoomSoundProto", title, WS_OVERLAPPEDWINDOW,
                       CW_USEDEFAULT, CW_USEDEFAULT, 640, 120,
                       NULL, NULL, hi, NULL);
    if (!hw) return 1;
    ShowWindow(hw, show);

    memset(&wf, 0, sizeof wf);
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = 2;
    wf.nSamplesPerSec = 44100;
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = 4;
    wf.nAvgBytesPerSec = 44100 * 4;
    if (waveOutOpen(&g_wo, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
        MessageBoxA(NULL, "waveOutOpen failed", "DoomSound-Proto",
                    MB_OK | MB_ICONERROR);
        return 1;
    }
    memset(&g_hdr, 0, sizeof g_hdr);
    g_hdr.lpData = (LPSTR)g_pcm;
    g_hdr.dwBufferLength = (DWORD)(r.frames * 4);
    g_hdr.dwFlags = WHDR_BEGINLOOP | WHDR_ENDLOOP;
    g_hdr.dwLoops = 0xFFFFFFFF;
    waveOutPrepareHeader(g_wo, &g_hdr, sizeof g_hdr);
    waveOutWrite(g_wo, &g_hdr, sizeof g_hdr);

    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    waveOutReset(g_wo);
    waveOutUnprepareHeader(g_wo, &g_hdr, sizeof g_hdr);
    waveOutClose(g_wo);
    free(g_pcm);
    return 0;
}
