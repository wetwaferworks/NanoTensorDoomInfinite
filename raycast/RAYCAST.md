# NanoTensor Doom: Infinite, Round 2: a DDA raycaster for the levels

Date: December 4, 2026. Direction: JD. Lab work: Elfie's bench.
Status: renderer built and verified; four frames rendered from the two
hand-made fixture levels. Nothing here is in the NTSE repo; this lives
in the lab beside the Round 1 material.

## What was built

`raycast.c`, pure C (libc and libm only), a first-person grid raycaster
in the Wolfenstein tradition. Build:

    cc -O2 -std=gnu11 -o raycast raycast.c -lm

Usage: `raycast LEVELFILE ANGLE_DEG OUT_TXT OUT_PPM`, where the angle
is a compass in map coordinates (0 east, 90 south, 180 west, 270
north) and the camera stands at the center of the level's S cell. The
level loader reuses the verifier's extraction rule (first maximal run
of equal-length symbol rows), so bare fixtures and raw model output
both load.

## The render-resolution decision

Generation stays on the small grid: a level is 10x10 cells, 37 to 52
tokens, per Round 1. The 320x240 figure JD asked for is the RENDER
resolution, not a generation size: the raycaster casts one ray per
character column and produces a frame of 320 character columns by 240
character rows. A bigger generated grid is a later question, and it is
a token-budget question, not a renderer question; the renderer already
handles any grid up to 64x64.

## DDA implementation notes

- Traversal is the classic Digital Differential Analyzer: per column,
  compute the ray through the camera plane (plane half-length 0.66,
  field of view 2*atan(0.66), about 66.8 degrees), then step cell to
  cell, always crossing whichever grid boundary (vertical or
  horizontal) is nearest next, until a solid cell is entered. Solid
  means `#` or `D`; out of bounds counts as wall.
- Wall slice height uses the perpendicular distance (the DDA side
  distance minus one delta step), which is the fisheye-corrected
  distance, so flat walls render flat.
- Shading: wall glyphs come from a six-band distance ramp
  (`@ # * + = -`, near to far). Faces perpendicular to the Y axis
  (north and south faces) shade one band darker than faces
  perpendicular to the X axis, which is what makes corners and
  corridor turns legible.
- The locked door is never drawn with wall glyphs. Door columns use
  `D` when near (perpendicular distance under 4) and `d` when far, so
  the door survives the shading system as its own readable thing. In
  the raster it is amber (bright near, dark far) against gray walls.
- Ceiling cells are blank, floor cells are `.`. The raster maps each
  character cell to a 4x4 pixel block (1280x960 PPM, converted to PNG
  with ffmpeg): near-black ceiling, dark brown floor, gray walls,
  amber door.

## Viewpoints

Both fixtures are rendered from S, main view facing east, turned view
facing south (a 90 degree turn). East is the main direction for both
levels because in both the locked door lies on the east side of the
start: in valid_1 the door is set into the wall spine east of S, and
in valid_2 it sits at the east end of the dividing wall. The south
views show what the player sees after turning toward the key side of
each level.

## What the pictures show

- valid_1, east: the wall spine fills the center at 3.5 cells, its
  west face flat and mid-gray. The locked door is the amber slab at
  columns 264 to 319, bright amber, unmistakably not wall. It runs off
  the right edge of the frame: from S the door face is wide enough
  (about 56 columns at that distance) that the 66 degree field of view
  clips it. The door reads clearly; the framing is the honest
  geometry, not a posed shot.
- valid_1, south: the long west corridor. The pillar at (2,5) stands
  as a gray block center-left, the far south wall steps down the left
  side in distance bands, and the west wall runs bright along the
  right. No door in this view (it is behind the spine, east), which is
  correct.
- valid_2, east: the open upper room. North wall close on the left,
  the east wall far ahead, and the locked door as a small dark-amber
  notch at columns 241 to 253 in the far wall line, exactly where the
  geometry puts it (its north face, about 7 cells away). Small, but
  the color separates it from every wall around it; it reads.
- valid_2, south: the dividing wall straight ahead at 2.5 cells, one
  flat band across the middle, west wall bright on the right. No door
  visible from this angle (its face is outside the view cone from S),
  which is also correct.

## Determinism check

The renderer is a pure function of level plus angle: no clock, no
random source, no environment input. All four views were rendered
twice into separate directories and compared with SHA-256: every
`.txt` frame and every `.ppm` raster is byte-identical across runs.
Frame hashes (txt):

    592aca4126c919b2f9d96c0c138b25fd1fc8475329e416ec0f5b04747dbcb994  frame_valid1_east.txt
    db692b3214e0fb6bf54e959ee0c96577aee1ed2fae8b44cf718e1150340d9637  frame_valid1_south.txt
    fcacc1a6b6317148427f1017da6d635e20b5d73bfd3d6b9157be6021445e4166  frame_valid2_east.txt
    254406cd864696a9ab2f5be3d28b35a3a17afe355129ff1205310a141fda6063  frame_valid2_south.txt

## Honest limits

- Sprites are OUT this round. Exit, key, enemy, and health cells are
  treated as open floor and are not projected; a billboard pass with
  per-column depth testing is the obvious next step and was left out
  deliberately so the wall and door geometry could be verified clean
  first.
- No textures: walls are flat glyph bands. Banding is visible on
  grazing-angle walls (the stepped left edges in the east views);
  that is the distance ramp doing its job, not an artifact.
- One viewpoint per direction per level, both from S. Walkable
  multi-position renders wait on either generated levels worth walking
  or a deliberate fixture tour.
- The pictures are only as meaningful as the levels: both fixtures are
  hand-made. The renderer is ready for the first generated level the
  moment the probe produces one.

## Live probe status

The Round 1 Glimmer generation run is still alive and was not touched:
PID 2708, `nq2_glimmer_infer` on the U4 pack, sample 1 attempt 1,
started 16:17 UTC, about 39 minutes of CPU time at last check, no
completion marker in `runs/` yet. When a generated level lands, the
collection procedure is unchanged (extract, verify, and now render:
`raycast SAMPLE 0 out.txt out.ppm`).
