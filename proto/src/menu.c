/* menu.c - the launch menu. See menu.h for the contract.
   Pure framebuffer drawing and a key-driven state machine;
   no platform code, no game state. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "menu.h"
#include "hud.h" /* hud_draw_text: the last-resort font */

/* ---------------------------------------------------------------- */
/* Art                                                               */
/* ---------------------------------------------------------------- */

static int try_pic(const wadfile *wad, const char *name, doom_pic *p)
{
    return wad_decode_picture(wad, name, p) == 0;
}

void menu_init(menu_t *m, const wadfile *wad,
               const difficulty_t *diff, int preset, int mute)
{
    int c;
    memset(m, 0, sizeof(*m));
    m->has_titlepic = try_pic(wad, "TITLEPIC", &m->titlepic);
    m->has_m_doom = try_pic(wad, "M_DOOM", &m->m_doom);
    m->has_m_ngame = try_pic(wad, "M_NGAME", &m->m_ngame);
    m->has_m_option = try_pic(wad, "M_OPTION", &m->m_option);
    m->has_m_quitg = try_pic(wad, "M_QUITG", &m->m_quitg);
    m->has_skull[0] = try_pic(wad, "M_SKULL1", &m->skull[0]);
    m->has_skull[1] = try_pic(wad, "M_SKULL2", &m->skull[1]);
    for (c = 33; c < 127; c++) {
        char name[16];
        snprintf(name, sizeof(name), "STCFN%03d", c);
        m->has_stcfn[c] = try_pic(wad, name, &m->stcfn[c]);
    }
    m->screen = MENU_SCR_MAIN;
    m->sel = 0;
    m->diff = diff ? *diff : difficulty_defaults();
    m->preset = preset;
    m->mute = mute ? 1 : 0;
}

void menu_free(menu_t *m)
{
    int c, i;
    if (m->has_titlepic) doom_pic_free(&m->titlepic);
    if (m->has_m_doom) doom_pic_free(&m->m_doom);
    if (m->has_m_ngame) doom_pic_free(&m->m_ngame);
    if (m->has_m_option) doom_pic_free(&m->m_option);
    if (m->has_m_quitg) doom_pic_free(&m->m_quitg);
    for (i = 0; i < 2; i++)
        if (m->has_skull[i]) doom_pic_free(&m->skull[i]);
    for (c = 33; c < 127; c++)
        if (m->has_stcfn[c]) doom_pic_free(&m->stcfn[c]);
    memset(m, 0, sizeof(*m));
}

/* ---------------------------------------------------------------- */
/* Drawing helpers (virtual 320x200, scaled to the framebuffer)    */
/* ---------------------------------------------------------------- */

static int vscale(const image *fb)
{
    int s = fb->w / 320;
    return s < 1 ? 1 : s;
}

/* Draw a WAD picture with its top-left at virtual (vx, vy),
   magnified vmag times over the virtual scale, palette
   through PLAYPAL, dimmed to dim percent (100 = full). */
static void draw_pic(image *fb, const wadfile *wad, const doom_pic *pic,
                     int vx, int vy, int vmag, int dim)
{
    int S = vscale(fb) * vmag;
    int x, y;
    for (y = 0; y < pic->h * S; y++) {
        int sy = vy * vscale(fb) + y;
        int ty;
        if (sy < 0 || sy >= fb->h) continue;
        ty = y / S;
        for (x = 0; x < pic->w * S; x++) {
            int sx = vx * vscale(fb) + x;
            int tx;
            unsigned char c, rgb[3];
            if (sx < 0 || sx >= fb->w) continue;
            tx = x / S;
            if (!pic->alpha[ty * pic->w + tx]) continue;
            c = pic->idx[ty * pic->w + tx];
            wad_shade(wad, 0, c, rgb);
            if (dim != 100) {
                rgb[0] = (unsigned char)(rgb[0] * dim / 100);
                rgb[1] = (unsigned char)(rgb[1] * dim / 100);
                rgb[2] = (unsigned char)(rgb[2] * dim / 100);
            }
            img_put(fb, sx, sy, rgb[0], rgb[1], rgb[2]);
        }
    }
}

static void fill_rect_v(image *fb, int vx, int vy, int vw, int vh,
                        unsigned char r, unsigned char g, unsigned char b)
{
    int S = vscale(fb);
    int x, y;
    for (y = vy * S; y < (vy + vh) * S; y++) {
        if (y < 0 || y >= fb->h) continue;
        for (x = vx * S; x < (vx + vw) * S; x++) {
            if (x < 0 || x >= fb->w) continue;
            img_put(fb, x, y, r, g, b);
        }
    }
}

int menu_stcfn_count(const menu_t *m)
{
    int c, n = 0;
    for (c = 33; c < 127; c++)
        if (m->has_stcfn[c]) n++;
    return n;
}

/* The STCFN line height for this WAD (0 = no STCFN at all). */
static int stcfn_height(const menu_t *m)
{
    int c, h = 0;
    for (c = 33; c < 127; c++)
        if (m->has_stcfn[c] && m->stcfn[c].h > h) h = m->stcfn[c].h;
    return h;
}

static int glyph_w(const menu_t *m, int c)
{
    if (c == ' ') return 5;
    if (c >= 33 && c < 127 && m->has_stcfn[c]) return m->stcfn[c].w;
    if (c >= 'a' && c <= 'z' && m->has_stcfn[c - 'a' + 'A'])
        return m->stcfn[c - 'a' + 'A'].w;
    return 5;
}

static int text_width(const menu_t *m, const char *s)
{
    int w = 0;
    if (stcfn_height(m) == 0) {
        /* the fallback font: 3 px glyphs, 2 px gap, at its
           drawn magnification of 2 virtual px per glyph px */
        return (int)strlen(s) * 8;
    }
    for (; *s; s++) w += glyph_w(m, (unsigned char)*s) + 1;
    return w > 0 ? w - 1 : 0;
}

/* Draw one line of text at virtual (vx, vy), magnified vmag.
   STCFN when the WAD carries it, the built-in glyph font
   otherwise. White-ish Doom menu tint by default; the
   caller picks the color. */
static void draw_text(image *fb, const wadfile *wad, const menu_t *m,
                      int vx, int vy, const char *s, int vmag,
                      unsigned char r, unsigned char g, unsigned char b)
{
    int S = vscale(fb);
    if (stcfn_height(m) == 0) {
        /* fallback: hud_draw_text draws at an absolute
           framebuffer scale; 3 glyph px at scale S+1 reads
           close to STCFN's height at vmag 1 */
        char up[128];
        size_t i;
        for (i = 0; i < sizeof(up) - 1 && s[i]; i++)
            up[i] = (s[i] >= 'a' && s[i] <= 'z')
                        ? (char)(s[i] - 'a' + 'A') : s[i];
        up[i] = 0;
        hud_draw_text(fb, vx * S, vy * S, up, (S + 1) * vmag,
                      r, g, b);
        return;
    }
    {
        int cx = vx;
        for (; *s; s++) {
            int c = (unsigned char)*s;
            const doom_pic *pic = NULL;
            if (c >= 33 && c < 127 && m->has_stcfn[c])
                pic = &m->stcfn[c];
            else if (c >= 'a' && c <= 'z' &&
                     m->has_stcfn[c - 'a' + 'A'])
                pic = &m->stcfn[c - 'a' + 'A'];
            if (pic) {
                /* bottom-align on the line, tinted: STCFN is
                   drawn raw from the palette (the tint is
                   the font's own); the color args apply to
                   the fallback font only */
                int gy = vy + (stcfn_height(m) - pic->h) * vmag;
                draw_pic(fb, wad, pic, cx, gy, vmag, 100);
                cx += (pic->w + 1) * vmag;
            } else {
                cx += (glyph_w(m, c) + 1) * vmag;
            }
        }
        (void)r; (void)g; (void)b;
    }
}

static void draw_text_centered(image *fb, const wadfile *wad,
                               const menu_t *m, int vy, const char *s,
                               int vmag, unsigned char r,
                               unsigned char g, unsigned char b)
{
    int w = text_width(m, s) * vmag;
    draw_text(fb, wad, m, (320 - w) / 2, vy, s, vmag, r, g, b);
}

/* The skull cursor beside the selected row (rowtop, rowh in
   virtual px), or a plain marker when the WAD has none. */
static void draw_cursor(image *fb, const wadfile *wad, const menu_t *m,
                        int item_x, int rowtop, int rowh)
{
    int frame = (int)((m->anim / 16) % 2);
    if (m->has_skull[frame]) {
        const doom_pic *sk = &m->skull[frame];
        int y = rowtop + (rowh - sk->h) / 2;
        draw_pic(fb, wad, sk, item_x - sk->w - 8, y, 1, 100);
    } else {
        fill_rect_v(fb, item_x - 12, rowtop + rowh / 2 - 2, 5, 5,
                    255, 60, 40);
    }
}

/* ---------------------------------------------------------------- */
/* Screens                                                           */
/* ---------------------------------------------------------------- */

static void draw_background(image *fb, const wadfile *wad,
                            const menu_t *m)
{
    if (m->has_titlepic) {
        /* Doom dims the title picture behind its menu; so
           do we (55 percent) */
        draw_pic(fb, wad, &m->titlepic, 0, 0, 1, 55);
    } else {
        int y;
        for (y = 0; y < 200; y++)
            fill_rect_v(fb, 0, y, 320, 1,
                        (unsigned char)(24 + y / 8), 6, 6);
    }
    if (m->has_m_doom) {
        const doom_pic *p = &m->m_doom;
        draw_pic(fb, wad, p, (320 - p->w) / 2, 6, 1, 100);
    } else {
        draw_text_centered(fb, wad, m, 14, "DOOM INFINITE", 2,
                           255, 210, 120);
    }
}

static void draw_main(image *fb, const wadfile *wad, const menu_t *m)
{
    static const char *const names[4] = {
        "NEW GAME", "OPTIONS", "DIFFICULTY", "QUIT"
    };
    const doom_pic *items[4];
    int i, y = 108;
    items[0] = m->has_m_ngame ? &m->m_ngame : NULL;
    items[1] = m->has_m_option ? &m->m_option : NULL;
    items[2] = NULL; /* no M_ patch names difficulty */
    items[3] = m->has_m_quitg ? &m->m_quitg : NULL;
    for (i = 0; i < 4; i++) {
        int rowh = items[i] ? items[i]->h : stcfn_height(m);
        if (rowh < 10) rowh = 10;
        if (i == m->sel) draw_cursor(fb, wad, m, 104, y, rowh);
        if (items[i])
            draw_pic(fb, wad, items[i], 104, y, 1, 100);
        else
            draw_text(fb, wad, m, 104, y, names[i], 1,
                      255, 255, 255);
        y += rowh + 8;
    }
    {
        char line[96];
        snprintf(line, sizeof(line), "DIFFICULTY: %s",
                 difficulty_preset_name(m->preset));
        draw_text_centered(fb, wad, m, 186, line, 1, 200, 200, 200);
    }
}

static void draw_difficulty(image *fb, const wadfile *wad,
                            const menu_t *m)
{
    static const char *const names[4] = {
        "GENTLE", "STANDARD", "RELENTLESS", "CUSTOM"
    };
    int i, y = 96;
    difficulty_t show;
    char line[128];
    draw_text_centered(fb, wad, m, 76, "DIFFICULTY", 2,
                       255, 210, 120);
    for (i = 0; i < 4; i++) {
        int rowh = stcfn_height(m);
        if (rowh < 10) rowh = 10;
        if (i == m->sel) draw_cursor(fb, wad, m, 110, y, rowh);
        draw_text(fb, wad, m, 110, y, names[i], 1, 255, 255, 255);
        y += rowh + 7;
    }
    show = (m->sel == DIFF_PRESET_CUSTOM)
               ? m->diff
               : difficulty_preset_values(m->sel);
    snprintf(line, sizeof(line), "DAMAGE %.2f   DENSITY %.2f",
             show.enemy_damage_scale, show.enemy_density_scale);
    draw_text_centered(fb, wad, m, 160, line, 1, 200, 200, 200);
    snprintf(line, sizeof(line), "PICKUPS %.2f   RAMP %.3f",
             show.pickup_scale, show.ramp_per_level);
    draw_text_centered(fb, wad, m, 174, line, 1, 200, 200, 200);
    draw_text_centered(fb, wad, m, 188,
                       "ENTER: SELECT    ESC: BACK", 1,
                       160, 160, 160);
}

static void draw_options(image *fb, const wadfile *wad,
                         const menu_t *m)
{
    static const char *const labels[5] = {
        "ENEMY DAMAGE", "ENEMY DENSITY", "PICKUPS",
        "RAMP PER LEVEL", "SOUND"
    };
    double vals[4], los[4], his[4];
    int i, y = 92;
    vals[0] = m->diff.enemy_damage_scale;
    vals[1] = m->diff.enemy_density_scale;
    vals[2] = m->diff.pickup_scale;
    vals[3] = m->diff.ramp_per_level;
    los[0] = DIFF_DAMAGE_MIN;  his[0] = DIFF_DAMAGE_MAX;
    los[1] = DIFF_DENSITY_MIN; his[1] = DIFF_DENSITY_MAX;
    los[2] = DIFF_PICKUP_MIN;  his[2] = DIFF_PICKUP_MAX;
    los[3] = DIFF_RAMP_MIN;    his[3] = DIFF_RAMP_MAX;
    draw_text_centered(fb, wad, m, 70, "OPTIONS", 2,
                       255, 210, 120);
    for (i = 0; i < 5; i++) {
        int rowh = stcfn_height(m);
        if (rowh < 12) rowh = 12;
        if (i == m->sel) draw_cursor(fb, wad, m, 36, y, rowh);
        draw_text(fb, wad, m, 36, y, labels[i], 1, 255, 255, 255);
        if (i < 4) {
            int bx = 168, bw = 88;
            double frac = (vals[i] - los[i]) / (his[i] - los[i]);
            int fill = (int)(frac * bw + 0.5);
            char vbuf[32];
            fill_rect_v(fb, bx, y + 2, bw, 7, 52, 52, 52);
            if (fill > 0)
                fill_rect_v(fb, bx, y + 2, fill, 7, 205, 32, 24);
            snprintf(vbuf, sizeof(vbuf),
                     i == 3 ? "%.3f" : "%.2f", vals[i]);
            draw_text(fb, wad, m, 264, y, vbuf, 1, 255, 255, 255);
        } else {
            draw_text(fb, wad, m, 168, y, m->mute ? "OFF" : "ON",
                      1, 255, 255, 255);
        }
        y += rowh + 9;
    }
    {
        char line[96];
        snprintf(line, sizeof(line), "DIFFICULTY: %s",
                 difficulty_preset_name(m->preset));
        draw_text_centered(fb, wad, m, 186, line, 1, 200, 200, 200);
    }
}

void menu_draw(menu_t *m, image *fb, const wadfile *wad)
{
    draw_background(fb, wad, m);
    if (m->screen == MENU_SCR_MAIN)
        draw_main(fb, wad, m);
    else if (m->screen == MENU_SCR_DIFFICULTY)
        draw_difficulty(fb, wad, m);
    else
        draw_options(fb, wad, m);
    m->anim++;
}

/* ---------------------------------------------------------------- */
/* Keys                                                              */
/* ---------------------------------------------------------------- */

static double snap3(double v)
{
    return floor(v * 1000.0 + 0.5) / 1000.0;
}

static int adjust_slider(menu_t *m, int row, int dir)
{
    double *p, step, lo, hi, old;
    switch (row) {
    case 0: p = &m->diff.enemy_damage_scale;
            step = 0.1; lo = DIFF_DAMAGE_MIN; hi = DIFF_DAMAGE_MAX;
            break;
    case 1: p = &m->diff.enemy_density_scale;
            step = 0.1; lo = DIFF_DENSITY_MIN; hi = DIFF_DENSITY_MAX;
            break;
    case 2: p = &m->diff.pickup_scale;
            step = 0.1; lo = DIFF_PICKUP_MIN; hi = DIFF_PICKUP_MAX;
            break;
    default: p = &m->diff.ramp_per_level;
            step = 0.005; lo = DIFF_RAMP_MIN; hi = DIFF_RAMP_MAX;
            break;
    }
    old = *p;
    *p = snap3(old + dir * step);
    if (*p < lo) *p = lo;
    if (*p > hi) *p = hi;
    return *p != old;
}

int menu_key(menu_t *m, int key)
{
    if (m->screen == MENU_SCR_MAIN) {
        switch (key) {
        case MENU_KEY_UP:
            m->sel = (m->sel + 3) % 4;
            return MENU_ACT_NONE;
        case MENU_KEY_DOWN:
            m->sel = (m->sel + 1) % 4;
            return MENU_ACT_NONE;
        case MENU_KEY_ESC:
            return MENU_ACT_QUIT;
        case MENU_KEY_ENTER:
            if (m->sel == 0) {
                m->screen = MENU_SCR_DIFFICULTY;
                m->diff_for_start = 1;
                m->sel = m->preset;
            } else if (m->sel == 1) {
                m->screen = MENU_SCR_OPTIONS;
                m->sel = 0;
            } else if (m->sel == 2) {
                m->screen = MENU_SCR_DIFFICULTY;
                m->diff_for_start = 0;
                m->sel = m->preset;
            } else {
                return MENU_ACT_QUIT;
            }
            return MENU_ACT_NONE;
        default:
            return MENU_ACT_NONE;
        }
    }
    if (m->screen == MENU_SCR_DIFFICULTY) {
        switch (key) {
        case MENU_KEY_UP:
            m->sel = (m->sel + 3) % 4;
            return MENU_ACT_NONE;
        case MENU_KEY_DOWN:
            m->sel = (m->sel + 1) % 4;
            return MENU_ACT_NONE;
        case MENU_KEY_ESC:
            m->screen = MENU_SCR_MAIN;
            m->sel = m->diff_for_start ? 0 : 2;
            return MENU_ACT_NONE;
        case MENU_KEY_ENTER: {
            int act = MENU_ACT_NONE;
            if (m->sel != DIFF_PRESET_CUSTOM) {
                difficulty_t pv = difficulty_preset_values(m->sel);
                if (memcmp(&pv, &m->diff, sizeof(pv)) != 0) {
                    m->diff = pv;
                    m->dirty = 1;
                    act = MENU_ACT_CHANGED;
                }
                m->preset = m->sel;
            }
            if (m->diff_for_start) return MENU_ACT_START;
            m->screen = MENU_SCR_MAIN;
            m->sel = 2;
            return act;
        }
        default:
            return MENU_ACT_NONE;
        }
    }
    /* OPTIONS */
    switch (key) {
    case MENU_KEY_UP:
        m->sel = (m->sel + 4) % 5;
        return MENU_ACT_NONE;
    case MENU_KEY_DOWN:
        m->sel = (m->sel + 1) % 5;
        return MENU_ACT_NONE;
    case MENU_KEY_ESC:
        m->screen = MENU_SCR_MAIN;
        m->sel = 1;
        return MENU_ACT_NONE;
    case MENU_KEY_LEFT:
    case MENU_KEY_RIGHT: {
        int dir = key == MENU_KEY_RIGHT ? 1 : -1;
        if (m->sel < 4) {
            if (adjust_slider(m, m->sel, dir)) {
                m->preset = difficulty_matching_preset(&m->diff);
                m->dirty = 1;
                return MENU_ACT_CHANGED;
            }
        } else {
            m->mute = !m->mute;
            m->dirty = 1;
            return MENU_ACT_CHANGED;
        }
        return MENU_ACT_NONE;
    }
    case MENU_KEY_ENTER:
        if (m->sel == 4) {
            m->mute = !m->mute;
            m->dirty = 1;
            return MENU_ACT_CHANGED;
        }
        return MENU_ACT_NONE;
    default:
        return MENU_ACT_NONE;
    }
}
