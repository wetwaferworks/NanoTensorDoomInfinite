#ifndef RENDER3D_H
#define RENDER3D_H

#include "img.h"
#include "level.h"
#include "wad.h"

/* True 3D software renderer for the lab grid levels (Phase E
   prototype). Wall cells become textured polygon quads, floor and
   ceiling are textured planes, and the camera has yaw AND pitch
   (true freelook). Per-pixel depth buffer, perspective-correct
   texture mapping, COLORMAP distance shading like the raycaster.

   World axes: x = grid x (east), y = up, z = grid y (south).
   A cell spans [cx, cx+1] x [cy, cy+1] in world x/z; walls run
   from y=0 (floor) to y=1 (ceiling). Yaw 0 faces +x (east), the
   same convention as the 2.5D engine's angle 0. Positive pitch
   looks up. */

typedef struct {
    double px, py, pz; /* camera position; py is eye height */
    double yaw;        /* radians, 0 = east, + turns toward south */
    double pitch;      /* radians, + looks up */
    double fov_y;      /* vertical field of view, radians */
} camera3d;

typedef struct scene3d scene3d;

/* Build render geometry and load art from the WAD. The level and
   WAD are borrowed, not owned. Returns NULL on failure. */
scene3d *scene3d_build(const level *lv, const wadfile *wad);
void scene3d_free(scene3d *sc);

/* Render one frame into fb (fb->w x fb->h). Deterministic: the
   same scene and camera give byte-identical output. */
void render3d(scene3d *sc, const camera3d *cam, image *fb);

#endif
