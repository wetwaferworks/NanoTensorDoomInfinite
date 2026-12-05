/* Win32 front end for the Phase E 3D prototype.
   WASD/arrows move, mouse look with pitch (click to capture,
   Esc quits), Shift runs. Renders at 640x480 into a DIB and
   stretches it to the window. No dependencies beyond the system
   DLLs every Windows program links.

   File lookup (all beside the exe unless given on the command
   line): level = arg1, else level.txt, else
   Doom3D-Proto-level.txt. WAD = arg2, else freedoom2.wad, else
   DOOM2.WAD / doom2.wad (your own copy works too). */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "img.h"
#include "level.h"
#include "render3d.h"
#include "wad.h"

#define VW 640
#define VH 480
#define PI 3.14159265358979323846

static wadfile g_wad;
static level g_lv;
static scene3d *g_sc;
static image *g_fb;
static unsigned long g_dib[VW * VH];
static BITMAPINFO g_bmi;

static double g_px, g_pz, g_yaw, g_pitch;
static int g_mouse_captured;
static int g_keys[256];
static int g_running = 1;

static void exe_dir(char *out, int cap)
{
    char path[MAX_PATH];
    int n = (int)GetModuleFileNameA(NULL, path, MAX_PATH), i;
    for (i = n - 1; i >= 0; i--)
        if (path[i] == '\\' || path[i] == '/') { path[i] = 0; break; }
    snprintf(out, (size_t)cap, "%s", path);
}

static int file_exists(const char *p)
{
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static void try_path(char *out, int cap, const char *dir, const char *name)
{
    snprintf(out, (size_t)cap, "%s\\%s", dir, name);
}

static void blit(HWND hwnd)
{
    HDC hdc = GetDC(hwnd);
    RECT cr;
    int i;
    GetClientRect(hwnd, &cr);
    for (i = 0; i < VW * VH; i++) {
        unsigned char *p = g_fb->rgb + i * 3;
        g_dib[i] = ((unsigned long)p[0] << 16) |
                   ((unsigned long)p[1] << 8) | (unsigned long)p[2];
    }
    StretchDIBits(hdc, 0, 0, cr.right, cr.bottom, 0, 0, VW, VH,
                  g_dib, &g_bmi, DIB_RGB_COLORS, SRCCOPY);
    ReleaseDC(hwnd, hdc);
}

static void mouse_capture_on(HWND hwnd)
{
    RECT cr;
    POINT c;
    GetClientRect(hwnd, &cr);
    c.x = (cr.left + cr.right) / 2;
    c.y = (cr.top + cr.bottom) / 2;
    ClientToScreen(hwnd, &c);
    SetCapture(hwnd);
    ShowCursor(FALSE);
    SetCursorPos(c.x, c.y);
    g_mouse_captured = 1;
}

static int solid_at(double x, double z)
{
    return level_solid(&g_lv, (int)floor(x), (int)floor(z));
}

static int blocked(double x, double z)
{
    const double r = 0.22;
    return solid_at(x - r, z - r) || solid_at(x + r, z - r) ||
           solid_at(x - r, z + r) || solid_at(x + r, z + r);
}

static void step(double dt)
{
    double sp = (g_keys[VK_SHIFT] & 0x80) ? 5.4 : 3.1;
    double fx = cos(g_yaw), fz = sin(g_yaw);
    double rx = -fz, rz = fx; /* right = forward x up = (-fz, 0, fx) */
    double mx = 0, mz = 0, nx, nz;
    if (g_keys['W'] || g_keys[VK_UP]) { mx += fx; mz += fz; }
    if (g_keys['S'] || g_keys[VK_DOWN]) { mx -= fx; mz -= fz; }
    if (g_keys['D']) { mx += rx; mz += rz; }
    if (g_keys['A']) { mx -= rx; mz -= rz; }
    if (g_keys[VK_LEFT]) g_yaw -= 2.4 * dt;
    if (g_keys[VK_RIGHT]) g_yaw += 2.4 * dt;
    if (mx != 0 || mz != 0) {
        double il = sp * dt / sqrt(mx * mx + mz * mz);
        mx *= il; mz *= il;
        nx = g_px + mx;
        if (!blocked(nx, g_pz)) g_px = nx;
        nz = g_pz + mz;
        if (!blocked(g_px, nz)) g_pz = nz;
    }
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_DESTROY:
        g_running = 0;
        PostQuitMessage(0);
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) {
            g_running = 0;
            DestroyWindow(hwnd);
            return 0;
        }
        if (wp < 256) g_keys[wp] = 0x80;
        return 0;
    case WM_KEYUP:
        if (wp < 256) g_keys[wp] = 0;
        return 0;
    case WM_LBUTTONDOWN:
        if (!g_mouse_captured) mouse_capture_on(hwnd);
        return 0;
    case WM_MOUSEMOVE:
        if (g_mouse_captured) {
            RECT cr;
            POINT c, p;
            GetClientRect(hwnd, &cr);
            c.x = (cr.left + cr.right) / 2;
            c.y = (cr.top + cr.bottom) / 2;
            ClientToScreen(hwnd, &c);
            GetCursorPos(&p);
            g_yaw += (p.x - c.x) * 0.0026;
            g_pitch -= (p.y - c.y) * 0.0026;
            if (g_pitch > 1.35) g_pitch = 1.35;
            if (g_pitch < -1.35) g_pitch = -1.35;
            if (p.x != c.x || p.y != c.y) SetCursorPos(c.x, c.y);
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        EndPaint(hwnd, &ps);
        return 0;
    }
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE prev, LPSTR cmd, int show)
{
    char dir[MAX_PATH], levelpath[MAX_PATH], wadpath[MAX_PATH];
    char msg[1024];
    WNDCLASSA wc;
    HWND hwnd;
    LARGE_INTEGER freq, last, now;
    camera3d cam;
    (void)prev; (void)cmd;

    exe_dir(dir, sizeof dir);
    /* command line: arg1 = level, arg2 = wad (simple split) */
    levelpath[0] = wadpath[0] = 0;
    {
        char *a1 = NULL, *a2 = NULL, *s = cmd;
        while (*s == ' ') s++;
        if (*s) { a1 = s; while (*s && *s != ' ') s++; if (*s) *s++ = 0; }
        while (*s == ' ') s++;
        if (*s) a2 = s;
        if (a1) snprintf(levelpath, sizeof levelpath, "%s", a1);
        if (a2) snprintf(wadpath, sizeof wadpath, "%s", a2);
    }
    if (!levelpath[0]) {
        try_path(levelpath, sizeof levelpath, dir, "level.txt");
        if (!file_exists(levelpath))
            try_path(levelpath, sizeof levelpath, dir, "Doom3D-Proto-level.txt");
    }
    if (!wadpath[0]) {
        try_path(wadpath, sizeof wadpath, dir, "freedoom2.wad");
        if (!file_exists(wadpath)) {
            try_path(wadpath, sizeof wadpath, dir, "DOOM2.WAD");
            if (!file_exists(wadpath))
                try_path(wadpath, sizeof wadpath, dir, "doom2.wad");
        }
    }

    if (wad_load(wadpath, &g_wad) != 0) {
        snprintf(msg, sizeof msg, "Cannot load WAD:\n%s", wadpath);
        MessageBoxA(NULL, msg, "Doom3D Proto", MB_ICONERROR);
        return 1;
    }
    if (level_load(levelpath, &g_lv) != 0) {
        snprintf(msg, sizeof msg, "Cannot load level:\n%s", levelpath);
        MessageBoxA(NULL, msg, "Doom3D Proto", MB_ICONERROR);
        return 1;
    }
    g_sc = scene3d_build(&g_lv, &g_wad);
    g_fb = img_new(VW, VH);
    if (!g_sc || !g_fb) {
        MessageBoxA(NULL, "Scene build failed", "Doom3D Proto", MB_ICONERROR);
        return 1;
    }
    g_px = g_lv.startx; g_pz = g_lv.starty;
    g_yaw = 0.0; g_pitch = 0.0;

    memset(&g_bmi, 0, sizeof g_bmi);
    g_bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    g_bmi.bmiHeader.biWidth = VW;
    g_bmi.bmiHeader.biHeight = -VH;
    g_bmi.bmiHeader.biPlanes = 1;
    g_bmi.bmiHeader.biBitCount = 32;

    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hi;
    wc.lpszClassName = "Doom3DProto";
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    RegisterClassA(&wc);
    hwnd = CreateWindowExA(0, "Doom3DProto",
                           "NanoTensor Doom: Infinite - Phase E 3D Prototype",
                           WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                           976, 759, NULL, NULL, hi, NULL);
    if (!hwnd) return 1;
    ShowWindow(hwnd, show);

    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&last);
    while (g_running) {
        MSG m;
        double dt;
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT) { g_running = 0; break; }
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
        if (!g_running) break;
        {
            int i;
            for (i = 0; i < 256; i++)
                if (g_keys[i] == 0x80 && !(GetAsyncKeyState(i) & 0x8000))
                    g_keys[i] = 0;
        }
        QueryPerformanceCounter(&now);
        dt = (double)(now.QuadPart - last.QuadPart) / (double)freq.QuadPart;
        last = now;
        if (dt > 0.05) dt = 0.05;
        if (dt <= 0) dt = 0.001;
        step(dt);
        cam.px = g_px; cam.py = 0.5; cam.pz = g_pz;
        cam.yaw = g_yaw; cam.pitch = g_pitch;
        cam.fov_y = 66.0 * PI / 180.0;
        render3d(g_sc, &cam, g_fb);
        blit(hwnd);
        Sleep(1);
    }
    return 0;
}
