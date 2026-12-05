/* True 3D software polygon renderer, integrated into the main
   game from the Phase E prototype (proto3d/). Pipeline: decode
   the art once at scene build; per frame, read wall faces from
   the live grid, transform to camera space, clip against the
   near plane, project, and rasterize triangles with
   perspective-correct texturing and a per-pixel depth buffer.
   Floor and ceiling are two large textured quads. Entities
   render as cylindrical billboards after the opaque pass,
   depth-tested per pixel, at their live positions. */

#include "render3d.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NEAR_Z 0.05
#define WALL_TOP 1.0
#define LEAF_BOTTOM 0.75 /* an opened door's raised leaf hangs
                            in the top quarter of the doorway,
                            as in the raycaster */

typedef struct {
    const unsigned char *idx;   /* palette indices, w*h */
    const unsigned char *alpha; /* NULL, or w*h 0/1 opacity */
    int w, h;
    int wrap; /* 1 = tile in u and v, 0 = clamp */
} texview;

/* Per-entity art, decoded once at build. Position, taken state
   and hit flash are NOT stored here: they are read from the
   live entity every frame, so a hunting enemy, a consumed
   pickup and a corpse all render as they are, not as they
   were when the level started. */
typedef struct {
    doom_pic pic;     /* decoded sprite (owned) */
    int have_pic;     /* 0 = draw a solid color quad instead */
    unsigned char r, g, b; /* fallback color */
    double w, h;      /* world size */
} entart;

struct scene3d {
    const level *lv;
    const wadfile *wad;
    doom_tex wall_tex;
    doom_tex door_tex;
    int have_wall, have_door;
    unsigned char floor_flat[64 * 64];
    unsigned char ceil_flat[64 * 64];
    int have_floor, have_ceil;
    unsigned char exit_flat[64 * 64]; /* the teleporter pad */
    int have_exit_flat;
    unsigned char floor_rgb[3], ceil_rgb[3]; /* fallbacks */
    entart *arts; /* one per level entity, index-parallel */
    int narts;
    double exitx, exitz; /* exit cell center, -1 when absent */
};

/* ---------- texture loading helpers ---------- */

static int load_flat(const wadfile *wad, const char *const *names,
                     unsigned char out[64 * 64])
{
    int i;
    for (i = 0; names[i]; i++) {
        int li = wad_find(wad, names[i]);
        int size = 0;
        const unsigned char *p;
        if (li < 0) continue;
        p = wad_lump(wad, li, &size);
        if (p && size >= 64 * 64) {
            memcpy(out, p, 64 * 64);
            return 0;
        }
    }
    return -1;
}

static int try_sprite(const wadfile *wad, const char *const *names,
                      doom_pic *out)
{
    int i;
    for (i = 0; names[i]; i++)
        if (wad_decode_picture(wad, names[i], out) == 0) return 0;
    return -1;
}

/* ---------- scene build ---------- */

scene3d *scene3d_build(const level *lv, const wadfile *wad)
{
    static const char *floor_names[] = { "FLOOR4_8", "FLOOR5_1", "FLAT5_1", NULL };
    static const char *ceil_names[] = { "CEIL3_5", "CEIL1_2", "FLAT1_1", NULL };
    static const char *exit_names[] = { "GATE1", "GATE2", "GATE3", "GATE4", "FLAT14", NULL };
    scene3d *sc = (scene3d *)calloc(1, sizeof(scene3d));
    int i;
    if (!sc) return NULL;
    sc->lv = lv;
    sc->wad = wad;
    sc->exitx = sc->exitz = -1;

    sc->have_wall = wad_composite_texture(wad, lv->wall_tex, &sc->wall_tex) == 0;
    if (!sc->have_wall)
        sc->have_wall = wad_composite_texture(wad, "STARTAN3", &sc->wall_tex) == 0;
    sc->have_door = wad_composite_texture(wad, lv->door_tex, &sc->door_tex) == 0;
    if (!sc->have_door) sc->door_tex = sc->wall_tex, sc->have_door = sc->have_wall;

    sc->have_floor = load_flat(wad, floor_names, sc->floor_flat) == 0;
    sc->have_ceil = load_flat(wad, ceil_names, sc->ceil_flat) == 0;
    sc->have_exit_flat = load_flat(wad, exit_names, sc->exit_flat) == 0;
    sc->floor_rgb[0] = 76; sc->floor_rgb[1] = 64; sc->floor_rgb[2] = 52;
    sc->ceil_rgb[0] = 48; sc->ceil_rgb[1] = 44; sc->ceil_rgb[2] = 44;

    /* exit pad position */
    if (lv->has_exit) {
        sc->exitx = lv->exitx;
        sc->exitz = lv->exity;
    }

    /* entity art, index-parallel to lv->ents */
    sc->arts = (entart *)calloc((size_t)(lv->nents > 0 ? lv->nents : 1),
                                sizeof(entart));
    if (!sc->arts) { scene3d_free(sc); return NULL; }
    sc->narts = lv->nents;
    for (i = 0; i < lv->nents; i++) {
        const entity *e = &lv->ents[i];
        entart *b = &sc->arts[i];
        char spr[16];
        const char *cands[4];
        int nc = 0;
        b->r = 200; b->g = 40; b->b = 200; /* loud fallback */
        switch (e->kind) {
        case 'E':
            snprintf(spr, sizeof spr, "%sA1", lv->enemy_sprite);
            cands[nc++] = spr;
            b->r = 160; b->g = 30; b->b = 30;
            break;
        case 'K': cands[nc++] = "BKEYA0"; cands[nc++] = "BKEYA1";
                  b->r = 240; b->g = 210; b->b = 40; break;
        case 'H': cands[nc++] = "MEDIA0";
                  b->r = 230; b->g = 230; b->b = 230; break;
        case 'A': cands[nc++] = "AMMOA0"; cands[nc++] = "CLIPA0";
                  cands[nc++] = "BROKA0";
                  b->r = 170; b->g = 140; b->b = 70; break;
        case 'R': cands[nc++] = "ARM1A0"; cands[nc++] = "BON2A0";
                  b->r = 60; b->g = 220; b->b = 90; break;
        default: continue;
        }
        cands[nc] = NULL;
        b->have_pic = try_sprite(wad, cands, &b->pic) == 0;
        if (b->have_pic) {
            /* 128 sprite pixels = 1 world unit of height */
            b->h = b->pic.h / 128.0;
            b->w = b->pic.w / 128.0;
        } else {
            b->w = 0.5; b->h = 0.7;
        }
        if (b->h > 1.6) { b->w *= 1.6 / b->h; b->h = 1.6; }
    }
    return sc;
}

void scene3d_free(scene3d *sc)
{
    int i;
    if (!sc) return;
    if (sc->have_wall) doom_tex_free(&sc->wall_tex);
    if (sc->have_door && sc->door_tex.idx != sc->wall_tex.idx)
        doom_tex_free(&sc->door_tex);
    if (sc->arts) {
        for (i = 0; i < sc->narts; i++)
            if (sc->arts[i].have_pic) doom_pic_free(&sc->arts[i].pic);
        free(sc->arts);
    }
    free(sc);
}

int scene3d_has_walls(const scene3d *sc)
{
    return sc && sc->have_wall;
}

/* ---------- rasterizer ---------- */

typedef struct {
    float cz;        /* view depth (positive in front) */
    float sx, sy;    /* screen position */
    float u, v;      /* texture coordinates, texel units */
} vtx;

typedef struct {
    image *fb;
    float *zbuf;
    const wadfile *wad;
    const texview *tex; /* NULL = solid color */
    unsigned char sr, sg, sb; /* solid color */
    int light0;      /* extra colormap levels (face shading) */
} rctx;

static void shade_rgb(const rctx *rc, float cz, unsigned char palidx,
                      unsigned char *dst)
{
    int ll = (int)(cz * 2.6) + rc->light0;
    unsigned char rgb[3];
    if (ll < 0) ll = 0;
    if (ll > 31) ll = 31;
    wad_shade(rc->wad, ll, palidx, rgb);
    dst[0] = rgb[0]; dst[1] = rgb[1]; dst[2] = rgb[2];
}

static int texel_at(const texview *t, float u, float v)
{
    int iu = (int)floorf(u), iv = (int)floorf(v);
    if (t->wrap) {
        iu %= t->w;
        if (iu < 0) iu += t->w;
        iv %= t->h;
        if (iv < 0) iv += t->h;
    } else {
        if (iu < 0) iu = 0;
        if (iu >= t->w) iu = t->w - 1;
        if (iv < 0) iv = 0;
        if (iv >= t->h) iv = t->h - 1;
    }
    return iv * t->w + iu;
}

/* Rasterize one triangle with perspective-correct u, v. */
static void tri(rctx *rc, vtx a, vtx b, vtx c)
{
    image *fb = rc->fb;
    float area = (b.sx - a.sx) * (c.sy - a.sy) - (b.sy - a.sy) * (c.sx - a.sx);
    int x0, x1, y0, y1, x, y;
    float minx, miny, maxx, maxy;
    if (area == 0.0f) return;
    minx = a.sx < b.sx ? (a.sx < c.sx ? a.sx : c.sx) : (b.sx < c.sx ? b.sx : c.sx);
    maxx = a.sx > b.sx ? (a.sx > c.sx ? a.sx : c.sx) : (b.sx > c.sx ? b.sx : c.sx);
    miny = a.sy < b.sy ? (a.sy < c.sy ? a.sy : c.sy) : (b.sy < c.sy ? b.sy : c.sy);
    maxy = a.sy > b.sy ? (a.sy > c.sy ? a.sy : c.sy) : (b.sy > c.sy ? b.sy : c.sy);
    x0 = (int)floorf(minx); if (x0 < 0) x0 = 0;
    y0 = (int)floorf(miny); if (y0 < 0) y0 = 0;
    x1 = (int)ceilf(maxx); if (x1 > fb->w - 1) x1 = fb->w - 1;
    y1 = (int)ceilf(maxy); if (y1 > fb->h - 1) y1 = fb->h - 1;
    for (y = y0; y <= y1; y++) {
        for (x = x0; x <= x1; x++) {
            float px = x + 0.5f, py = y + 0.5f;
            float w0 = ((b.sx - px) * (c.sy - py) - (b.sy - py) * (c.sx - px)) / area;
            float w1 = ((c.sx - px) * (a.sy - py) - (c.sy - py) * (a.sx - px)) / area;
            float w2 = 1.0f - w0 - w1;
            float iz, cz, u, v;
            int pi;
            unsigned char *dst;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;
            iz = w0 / a.cz + w1 / b.cz + w2 / c.cz;
            if (iz <= 0.0f) continue;
            cz = 1.0f / iz;
            pi = y * fb->w + x;
            if (cz >= rc->zbuf[pi]) continue;
            u = (w0 * a.u / a.cz + w1 * b.u / b.cz + w2 * c.u / c.cz) * cz;
            v = (w0 * a.v / a.cz + w1 * b.v / b.cz + w2 * c.v / c.cz) * cz;
            dst = fb->rgb + pi * 3;
            if (rc->tex) {
                int ti = texel_at(rc->tex, u, v);
                if (rc->tex->alpha && !rc->tex->alpha[ti]) continue;
                shade_rgb(rc, cz, rc->tex->idx[ti], dst);
            } else {
                float f = 1.0f / (1.0f + cz * 0.12f);
                dst[0] = (unsigned char)(rc->sr * f);
                dst[1] = (unsigned char)(rc->sg * f);
                dst[2] = (unsigned char)(rc->sb * f);
            }
            rc->zbuf[pi] = cz;
        }
    }
}

/* camera-space polygon vertex before projection */
typedef struct { float x, y, z, u, v; } cvtx;

typedef struct {
    double rx, ry, rz; /* right */
    double ux, uy, uz; /* up */
    double fx, fy, fz; /* forward */
    double px, py, pz; /* camera position */
    double focal;      /* pixels */
    int hw, hh;        /* half width/height in pixels */
} view;

static cvtx to_cam(const view *vw, double x, double y, double z,
                   float u, float v)
{
    double dx = x - vw->px, dy = y - vw->py, dz = z - vw->pz;
    cvtx o;
    o.x = (float)(dx * vw->rx + dy * vw->ry + dz * vw->rz);
    o.y = (float)(dx * vw->ux + dy * vw->uy + dz * vw->uz);
    o.z = (float)(dx * vw->fx + dy * vw->fy + dz * vw->fz);
    o.u = u; o.v = v;
    return o;
}

static vtx project(const view *vw, const cvtx *p)
{
    vtx o;
    o.cz = p->z;
    o.sx = (float)(vw->hw + vw->focal * p->x / p->z);
    o.sy = (float)(vw->hh - vw->focal * p->y / p->z);
    o.u = p->u; o.v = p->v;
    return o;
}

/* Clip a camera-space polygon against z >= NEAR_Z and rasterize
   the resulting fan. poly has n vertices (convex). */
static void poly(rctx *rc, const view *vw, const cvtx *in, int n)
{
    cvtx buf[16];
    int m = 0, i;
    for (i = 0; i < n; i++) {
        const cvtx *cur = &in[i];
        const cvtx *prv = &in[(i + n - 1) % n];
        int cur_in = cur->z >= NEAR_Z, prv_in = prv->z >= NEAR_Z;
        if (cur_in != prv_in) {
            float t = (float)((NEAR_Z - prv->z) / (cur->z - prv->z));
            cvtx s;
            s.x = prv->x + t * (cur->x - prv->x);
            s.y = prv->y + t * (cur->y - prv->y);
            s.z = (float)NEAR_Z;
            s.u = prv->u + t * (cur->u - prv->u);
            s.v = prv->v + t * (cur->v - prv->v);
            if (m < 16) buf[m++] = s;
        }
        if (cur_in && m < 16) buf[m++] = *cur;
    }
    if (m < 3) return;
    {
        vtx p0 = project(vw, &buf[0]);
        for (i = 1; i + 1 < m; i++) {
            vtx p1 = project(vw, &buf[i]);
            vtx p2 = project(vw, &buf[i + 1]);
            tri(rc, p0, p1, p2);
        }
    }
}

/* One wall-style face of the cell (cx, cz), side s (0 = -x face,
   1 = +x, 2 = -z, 3 = +z), spanning y in [ylo, yhi] with texture
   rows v in [vlo, vhi] (texel units, v = 0 at the texture top).
   The winding matches the full-height faces in render3d. */
static void cell_face(rctx *rc, const view *vw, int cx, int cz, int s,
                      double ylo, double yhi,
                      const texview *t, float vlo, float vhi)
{
    double ax, az, bx, bz;
    cvtx q[4];
    if (s == 0)      { ax = cx;     az = cz;     bx = cx;     bz = cz + 1; }
    else if (s == 1) { ax = cx + 1; az = cz + 1; bx = cx + 1; bz = cz;     }
    else if (s == 2) { ax = cx + 1; az = cz;     bx = cx;     bz = cz;     }
    else             { ax = cx;     az = cz + 1; bx = cx + 1; bz = cz + 1; }
    rc->tex = t;
    rc->light0 = (s == 0 || s == 1) ? 2 : 0; /* fake AO by axis */
    q[0] = to_cam(vw, ax, ylo, az, 0, vhi);
    q[1] = to_cam(vw, bx, ylo, bz, (float)t->w, vhi);
    q[2] = to_cam(vw, bx, yhi, bz, (float)t->w, vlo);
    q[3] = to_cam(vw, ax, yhi, az, 0, vlo);
    poly(rc, vw, q, 4);
}

/* ---------- frame render ---------- */

void render3d(scene3d *sc, const camera3d *cam, image *fb)
{
    view vw;
    rctx rc;
    double cp = cos(cam->pitch), sp = sin(cam->pitch);
    double cy = cos(cam->yaw), sy = sin(cam->yaw);
    int cx, cyy, i;
    const level *lv = sc->lv;

    vw.fx = cy * cp; vw.fy = sp; vw.fz = sy * cp;
    /* right = forward x world-up(0,1,0) = (-fz, 0, fx). Facing
       east (yaw 0) right is +z (south); facing west right is
       north. Verified against the map: face east, right hand
       points south. */
    vw.rx = -vw.fz; vw.ry = 0; vw.rz = vw.fx;
    {
        double il = 1.0 / sqrt(vw.rx * vw.rx + vw.rz * vw.rz);
        vw.rx *= il; vw.rz *= il;
    }
    /* up = right x forward */
    vw.ux = vw.ry * vw.fz - vw.rz * vw.fy;
    vw.uy = vw.rz * vw.fx - vw.rx * vw.fz;
    vw.uz = vw.rx * vw.fy - vw.ry * vw.fx;
    vw.px = cam->px; vw.py = cam->py; vw.pz = cam->pz;
    vw.focal = (fb->h * 0.5) / tan(cam->fov_y * 0.5);
    vw.hw = fb->w / 2; vw.hh = fb->h / 2;

    rc.fb = fb;
    rc.wad = sc->wad;
    rc.zbuf = (float *)malloc(sizeof(float) * (size_t)fb->w * fb->h);
    if (!rc.zbuf) return;
    for (i = 0; i < fb->w * fb->h; i++) rc.zbuf[i] = 1e30f;
    img_fill(fb, 0, 0, 0);

    /* floor and ceiling planes covering the whole map */
    {
        texview ft, ct;
        cvtx q[4];
        double x0 = -1, z0 = -1, x1 = lv->w + 1, z1 = lv->h + 1;
        ft.idx = sc->floor_flat; ft.alpha = NULL; ft.w = 64; ft.h = 64; ft.wrap = 1;
        ct.idx = sc->ceil_flat; ct.alpha = NULL; ct.w = 64; ct.h = 64; ct.wrap = 1;
        rc.light0 = 3;
        if (sc->have_floor) {
            rc.tex = &ft;
            q[0] = to_cam(&vw, x0, 0, z0, (float)(x0 * 64), (float)(z0 * 64));
            q[1] = to_cam(&vw, x1, 0, z0, (float)(x1 * 64), (float)(z0 * 64));
            q[2] = to_cam(&vw, x1, 0, z1, (float)(x1 * 64), (float)(z1 * 64));
            q[3] = to_cam(&vw, x0, 0, z1, (float)(x0 * 64), (float)(z1 * 64));
            poly(&rc, &vw, q, 4);
        } else {
            rc.tex = NULL;
            rc.sr = sc->floor_rgb[0]; rc.sg = sc->floor_rgb[1]; rc.sb = sc->floor_rgb[2];
            q[0] = to_cam(&vw, x0, 0, z0, 0, 0);
            q[1] = to_cam(&vw, x1, 0, z0, 0, 0);
            q[2] = to_cam(&vw, x1, 0, z1, 0, 0);
            q[3] = to_cam(&vw, x0, 0, z1, 0, 0);
            poly(&rc, &vw, q, 4);
        }
        rc.light0 = 5;
        if (sc->have_ceil) {
            rc.tex = &ct;
            q[0] = to_cam(&vw, x0, WALL_TOP, z0, (float)(x0 * 64), (float)(z0 * 64));
            q[1] = to_cam(&vw, x1, WALL_TOP, z0, (float)(x1 * 64), (float)(z0 * 64));
            q[2] = to_cam(&vw, x1, WALL_TOP, z1, (float)(x1 * 64), (float)(z1 * 64));
            q[3] = to_cam(&vw, x0, WALL_TOP, z1, (float)(x0 * 64), (float)(z1 * 64));
            poly(&rc, &vw, q, 4);
        } else {
            rc.tex = NULL;
            rc.sr = sc->ceil_rgb[0]; rc.sg = sc->ceil_rgb[1]; rc.sb = sc->ceil_rgb[2];
            q[0] = to_cam(&vw, x0, WALL_TOP, z0, 0, 0);
            q[1] = to_cam(&vw, x1, WALL_TOP, z0, 0, 0);
            q[2] = to_cam(&vw, x1, WALL_TOP, z1, 0, 0);
            q[3] = to_cam(&vw, x0, WALL_TOP, z1, 0, 0);
            poly(&rc, &vw, q, 4);
        }
    }

    /* Exit pad: a low teleporter platform on the exit cell,
       Doom's own level-exit device: a raised metal rim and a
       GATE flat on top, lit brighter than the floor around it
       so it stays unmistakably findable. (The first marker
       here was a flat bright-green quad; JD's review was that
       it did not read as Doom. The tall sign the raycaster
       used went the same way, in the same round.) */
    if (sc->exitx >= 0) {
        cvtx q[4];
        double x0 = sc->exitx - 0.45, x1 = sc->exitx + 0.45;
        double z0 = sc->exitz - 0.45, z1 = sc->exitz + 0.45;
        const double pad_top = 0.045;
        /* rim: four low faces in the wall texture's metal */
        if (sc->have_wall) {
            texview t;
            int s;
            t.idx = sc->wall_tex.idx; t.alpha = NULL;
            t.w = sc->wall_tex.w; t.h = sc->wall_tex.h;
            t.wrap = 1;
            rc.tex = &t;
            for (s = 0; s < 4; s++) {
                double ax, az, bx, bz;
                if (s == 0)      { ax = x0; az = z0; bx = x0; bz = z1; }
                else if (s == 1) { ax = x1; az = z1; bx = x1; bz = z0; }
                else if (s == 2) { ax = x1; az = z0; bx = x0; bz = z0; }
                else             { ax = x0; az = z1; bx = x1; bz = z1; }
                rc.light0 = 4;
                q[0] = to_cam(&vw, ax, 0, az, 0, 8);
                q[1] = to_cam(&vw, bx, 0, bz, 32, 8);
                q[2] = to_cam(&vw, bx, pad_top, bz, 32, 0);
                q[3] = to_cam(&vw, ax, pad_top, az, 0, 0);
                poly(&rc, &vw, q, 4);
            }
        }
        /* top: the GATE flat, world-aligned like every flat */
        rc.light0 = -4; /* machinery glow, by shading not magic */
        if (sc->have_exit_flat) {
            texview t;
            t.idx = sc->exit_flat; t.alpha = NULL;
            t.w = 64; t.h = 64; t.wrap = 1;
            rc.tex = &t;
            q[0] = to_cam(&vw, x0, pad_top, z0,
                          (float)((sc->exitx - 0.45) * 64),
                          (float)((sc->exitz - 0.45) * 64));
            q[1] = to_cam(&vw, x1, pad_top, z0,
                          (float)((sc->exitx + 0.45) * 64),
                          (float)((sc->exitz - 0.45) * 64));
            q[2] = to_cam(&vw, x1, pad_top, z1,
                          (float)((sc->exitx + 0.45) * 64),
                          (float)((sc->exitz + 0.45) * 64));
            q[3] = to_cam(&vw, x0, pad_top, z1,
                          (float)((sc->exitx - 0.45) * 64),
                          (float)((sc->exitz + 0.45) * 64));
            poly(&rc, &vw, q, 4);
        } else {
            rc.tex = NULL;
            rc.sr = 46; rc.sg = 110; rc.sb = 66;
            q[0] = to_cam(&vw, x0, pad_top, z0, 0, 0);
            q[1] = to_cam(&vw, x1, pad_top, z0, 0, 0);
            q[2] = to_cam(&vw, x1, pad_top, z1, 0, 0);
            q[3] = to_cam(&vw, x0, pad_top, z1, 0, 0);
            poly(&rc, &vw, q, 4);
        }
    }

    /* wall faces: for each solid cell, each side facing open
       space. Read from the live grid every frame, so a door
       that opens is open in the same frame. Opened doors ('d')
       draw only their raised leaf: the top quarter of the door
       texture hanging at the top of the doorway, exactly the
       raycaster's convention. */
    {
        /* side directions: 0 = -x face, 1 = +x, 2 = -z, 3 = +z */
        static const int dx[4] = { -1, 1, 0, 0 };
        static const int dz[4] = { 0, 0, -1, 1 };
        for (cyy = 0; cyy < lv->h; cyy++) {
            for (cx = 0; cx < lv->w; cx++) {
                char cell = lv->cells[cyy * lv->w + cx];
                int s;
                if (cell != '#' && cell != 'D' && cell != 'd') continue;
                for (s = 0; s < 4; s++) {
                    int nx = cx + dx[s], nz = cyy + dz[s];
                    char nc = (nx < 0 || nz < 0 || nx >= lv->w || nz >= lv->h)
                                  ? '#' : lv->cells[nz * lv->w + nx];
                    texview t;
                    if (nc == '#' || nc == 'D') continue;
                    if (cell == 'd') {
                        if (nc == 'd' || !sc->have_door) continue;
                        t.idx = sc->door_tex.idx; t.alpha = NULL;
                        t.w = sc->door_tex.w;
                        t.h = sc->door_tex.h;
                        t.wrap = 1;
                        cell_face(&rc, &vw, cx, cyy, s,
                                  LEAF_BOTTOM, WALL_TOP, &t,
                                  0.0f, (float)t.h * 0.25f);
                    } else if (cell == 'D' && sc->have_door) {
                        t.idx = sc->door_tex.idx; t.alpha = NULL;
                        t.w = sc->door_tex.w;
                        t.h = sc->door_tex.h;
                        t.wrap = 1;
                        cell_face(&rc, &vw, cx, cyy, s,
                                  0.0, WALL_TOP, &t,
                                  0.0f, (float)t.h);
                    } else if (sc->have_wall) {
                        t.idx = sc->wall_tex.idx; t.alpha = NULL;
                        t.w = sc->wall_tex.w;
                        t.h = sc->wall_tex.h;
                        t.wrap = 1;
                        cell_face(&rc, &vw, cx, cyy, s,
                                  0.0, WALL_TOP, &t,
                                  0.0f, (float)t.h);
                    }
                }
            }
        }
    }

    /* billboards, far to near, at the entities' live positions;
       taken entities (consumed pickups, dead enemies) are not
       drawn at all */
    if (lv->nents > 0 && sc->arts) {
        int *order = (int *)malloc(sizeof(int) * (size_t)lv->nents);
        if (order) {
            int n = 0, a, b;
            for (i = 0; i < lv->nents; i++)
                if (!lv->ents[i].taken) order[n++] = i;
            /* simple insertion sort by descending camera depth */
            for (a = 1; a < n; a++) {
                int key = order[a];
                double kx = lv->ents[key].x - vw.px;
                double kz = lv->ents[key].y - vw.pz;
                double kd = kx * vw.fx + kz * vw.fz;
                for (b = a - 1; b >= 0; b--) {
                    double ox = lv->ents[order[b]].x - vw.px;
                    double oz = lv->ents[order[b]].y - vw.pz;
                    double od = ox * vw.fx + oz * vw.fz;
                    if (od >= kd) break;
                    order[b + 1] = order[b];
                }
                order[b + 1] = key;
            }
            for (i = 0; i < n; i++) {
                const entity *e = &lv->ents[order[i]];
                const entart *art = &sc->arts[order[i]];
                double ex = vw.rx * art->w * 0.5;
                double ez = vw.rz * art->w * 0.5;
                cvtx q[4];
                /* A freshly hit enemy renders brightened while
                   its hit_flash lasts: a negative light offset
                   walks its shading up the colormap, the same
                   presentation signal as the raycaster's blend
                   to white. Written where the hit lands, read
                   only here. */
                int flash = (e->kind == 'E' && e->hit_flash > 0);
                if (art->have_pic) {
                    texview t;
                    t.idx = art->pic.idx; t.alpha = art->pic.alpha;
                    t.w = art->pic.w; t.h = art->pic.h;
                    t.wrap = 0;
                    rc.tex = &t;
                    rc.light0 = flash ? -10 : 0;
                    q[0] = to_cam(&vw, e->x - ex, 0, e->y - ez,
                                  0, (float)t.h);
                    q[1] = to_cam(&vw, e->x + ex, 0, e->y + ez,
                                  (float)t.w, (float)t.h);
                    q[2] = to_cam(&vw, e->x + ex, art->h, e->y + ez,
                                  (float)t.w, 0);
                    q[3] = to_cam(&vw, e->x - ex, art->h, e->y - ez,
                                  0, 0);
                    poly(&rc, &vw, q, 4);
                } else if (art->w > 0.0) {
                    rc.tex = NULL;
                    rc.sr = art->r; rc.sg = art->g; rc.sb = art->b;
                    rc.light0 = 0;
                    q[0] = to_cam(&vw, e->x - ex, 0, e->y - ez, 0, 0);
                    q[1] = to_cam(&vw, e->x + ex, 0, e->y + ez, 0, 0);
                    q[2] = to_cam(&vw, e->x + ex, art->h, e->y + ez, 0, 0);
                    q[3] = to_cam(&vw, e->x - ex, art->h, e->y - ez, 0, 0);
                    poly(&rc, &vw, q, 4);
                }
            }
            free(order);
        }
    }

    free(rc.zbuf);
}
