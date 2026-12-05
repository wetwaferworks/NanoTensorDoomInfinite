# Phase E Prototype: a true 3D renderer

December 4, 2026. Built in `doom-lab/proto3d/`, self-contained:
the WAD reader, level parser, image buffer and PNG writer are
copies of the `proto/` sources; nothing in `proto/` or the repo
was modified (one pen rule while the fix round is in flight).

## Verdict

The 3D road works on our own levels. A generated seed 1337
level renders as real geometry with correct perspective, our
WAD textures, and a camera that pitches freely, at 54 fps on
the shared bench VM at 640x480. JD's PC will run it far
faster; the renderer is not yet optimized and does not need
to be for this verdict.

## Approach

- **Grid to geometry.** Every solid cell (`#`, `D`) emits one
  textured quad per side that faces open space. Floor and
  ceiling are two large textured quads spanning the map,
  textured per cell from the WAD flats (FLOOR4_8, CEIL3_5,
  with the same fallback chains as the 2.5D engine).
- **Camera.** Position plus yaw and pitch build an orthonormal
  basis (right = forward x world up; up = right x forward).
  Vertices transform to camera space, polygons clip against
  the near plane (z >= 0.05), then project with a 66 degree
  vertical FOV. One bug was caught in proof: the first build
  had the right vector negated, which flipped pitch and
  mirrored the world; the scripted frames exposed it at once,
  which is what the scripted frames are for.
- **Rasterizer.** Triangles with barycentric interpolation of
  u/z, v/z, 1/z: perspective-correct texturing, no affine
  swim. A per-pixel float depth buffer resolves all occlusion;
  draw order does not matter for opaque geometry. Shading uses
  the WAD COLORMAP per pixel by view depth, plus a small
  per-axis face offset, the same look as the raycaster.
- **Billboards.** Enemies (level sprite prefix, A1 frame) and
  pickups (key, medikit, ammo, armor sprite candidates with
  colored-quad fallbacks) render as floor-anchored cylindrical
  billboards after the opaque pass, sorted far to near,
  alpha-tested and depth-tested per pixel against the wall
  buffer. The exit cell gets a bright floor pad quad.
- **Front end.** Win32 only for the prototype: window, DIB
  stretch blit, WASD and arrows, click-to-capture mouse look
  with recentering, pitch clamped to about 77 degrees, Shift
  runs, Esc quits, circle-vs-grid collision with axis
  separation. Imports: KERNEL32, USER32, GDI32, msvcrt only
  (objdump verified). Wine smoke test: the exe loaded the WAD
  and level and stayed in its window loop under Xvfb.
- **Headless proof.** A native build renders a fixed camera
  script to PNG: corridor run (level view), boss room (level
  view), the same spot pitched up 0.52 rad, and a pitched
  down shot over the exit pad. The script was run twice; all
  four frames are byte-identical between runs.

## Measured frame time

640x480, seed 1337 level 1 corridor shot, 300 renders:
**18.5 ms average (54 fps)** on the bench VM (shared 1.5
vCPU). The inner loop is a straightforward per-pixel
barycentric evaluator over full bounding boxes; a scanline
edge walker and early depth rejection are the obvious next
optimizations and were deliberately not needed here.

## Honest limits

- Flat world: one floor height, one ceiling height, no
  sectors, stairs, or over-under spaces. The grid format has
  no height data; adding heights is a level-format decision
  for JD, not a renderer limitation (the pipeline takes any
  quad).
- Sprites are cylindrical billboards, always facing the
  camera around the vertical axis, Doom style.
- No gameplay: no shooting, doors do not open, the key is
  scenery, levels do not chain. The prototype answers one
  question: can our levels live in true 3D? Yes.
- One WAD art set per level header, same as the 2.5D engine;
  DOOM2.WAD works in place of freedoom2.wad.

## Integration plan (Phase E2)

After the current fix round lands in `proto/`:

1. Port `render3d.c` into `proto/src/` as a second renderer
   behind the existing engine seam, selected at runtime
   (raycast / 3D), sharing the scene build (textures, flats,
   entities) with the raycaster where practical.
2. Feed it the live game state: player position and angle
   plus a new pitch field, entity taken/dead flags, door
   open state (`d` cells stop emitting faces), hit flash.
3. Re-run the full headless battery in both renderers; the
   event logs must stay byte-identical, since rendering is
   presentation only.
4. Then the fun questions for JD: variable wall heights,
   ramps, and looking down at a level from above the ceiling
   line, none of which the raycaster could ever offer.

Files: `src/render3d.c`, `src/render3d.h`, `src/win32_main.c`,
`src/headless_main.c`, `Makefile` (`make headless`, `make
win32`), proof frames in `frames/`.
