# NanoTensor Doom: Infinite, Playable Textured Prototype

Date: 2026-12-04. Lab: `~/workspace/nanotensor/doom-lab/proto/`.
Built at JD's direction (Dec 4, 2026): take the free Freedoom WAD
assets, and build a prototype we can actually walk around and play.
JD set the basic shape: small grid levels, a DDA raycaster, a WAD
texture library the level selects from by name, and walls, doors and
sprites constructed the classic way. Creative control inside that
shape was delegated to the implementer.

Everything runtime is pure C. The only external dependency anywhere
is SDL2, and only for the interactive front end. The headless tools
need nothing but libc and libm: even the PNG encoder is hand rolled
(stored-block zlib streams), so the headless build has zero library
dependencies beyond the C runtime.

## What was built

| File | Role |
|------|------|
| `src/wad.c`, `src/wad.h` | WAD reader: directory lookup, PLAYPAL, COLORMAP, Doom picture (patch) decoding, TEXTURE1/PNAMES texture compositing, flat color averaging |
| `src/level.c`, `src/level.h` | Grid level loader with the optional `@wall` / `@door` / `@enemy` palette header |
| `src/engine.c`, `src/engine.h` | Scene build, DDA texture-mapped raycaster with COLORMAP distance shading, billboard sprites with per-column depth occlusion, player movement with circle collision |
| `src/headless.c` | Scripted front end: reads a movement script, writes PNG frames |
| `src/sdl_main.c` | Interactive front end: SDL2 window, keyboard walking |
| `src/wadtool.c` | WAD inspection tool: info, texture/flat/sprite listings, texture and picture decoding tests to PNG |
| `src/pngw.c`, `src/img.c` | Self-contained PNG writer and RGB framebuffer |

## Assets: Freedoom 0.13.0

Source: the Freedoom project's official release on GitHub
(`https://github.com/freedoom/freedoom/releases/download/v0.13.0/freedoom-0.13.0.zip`,
the current stable release as of 2026-12-04, linked from
freedoom.github.io/download.html).

| Item | SHA-256 |
|------|---------|
| `assets/freedoom-0.13.0.zip` | `3f9b264f3e3ce503b4fb7f6bdcb1f419d93c7b546f4df3e874dd878db9688f59` |
| `assets/freedoom2.wad` | `a8772e088847032510d97ba2312406a6998f21cbab44d4ff10696faa9c0ecd4b` |

The zip hash matches the Freedoom project's own PGP-signed checksum
file, kept at `assets/freedoom-0.13.0-CHECKSUM`. License: Freedoom
assets are under a BSD-style license (free use, redistribution and
modification with attribution); the full text is at
`assets/LICENSE-FREEDOOM.txt` and contributor credits at
`assets/CREDITS.txt`. No id Software assets are used anywhere.

freedoom2.wad inventory, measured: 3,610 lumps, 963 wall textures,
34 COLORMAP light levels.

## Palette selection: the level picks its own art

The grid format is unchanged from the exploration memo. A level may
carry up to three header lines before the grid:

```
@wall STARTAN3
@door BIGDOOR2
@enemy TROO
##########
#S...#...#
...
```

- `@wall` names a TEXTURE1 texture used for every `#` cell.
- `@door` names a TEXTURE1 texture used for every `D` cell.
- `@enemy` names a sprite prefix; the `A1` front frame is used for
  every `E` cell.

Defaults when a line is absent: STARTAN3, BIGDOOR2, TROO. A name
that does not resolve in the WAD prints a warning and falls back
(door falls back to the wall texture), so a bad selection degrades
visibly instead of crashing.

Fixed assignments, chosen because they read well at distance: `K`
(the key) renders as the blue keycard sprite BKEYA0, `H` (health) as
the medikit MEDIA0. `X` (the exit) has no sprite in this prototype;
see known limits.

Worked examples in `levels/`:

- `level1.txt`: fixture level 1 with STARTAN3 walls, BIGDOOR2 door,
  TROO (Freedoom imp) as the enemy.
- `level1_compblue.txt`: the identical grid with `@wall COMPBLUE`.
  Same geometry, completely different room (frame
  `f01_start_compblue.png` next to `f01_start.png`).
- `level1_noenemy.txt`: level 1 with the enemy removed; used as the
  control for the sprite occlusion measurement.
- `level2.txt`: fixture level 2 with TEKWALL4 walls and POSS
  (zombieman) as the enemy.

## Playing it

Movement model: position and facing angle, walk 3.2 cells per second
(5.4 running), circle collision with radius 0.2 cells, axis separated
so you slide along walls. Doors are solid in this prototype: the
locked door is scenery and a wall for movement until an unlock pass
adds key logic (the verifier's solvability rules already treat it
that way; the game just does not open it yet).

Interactive controls (SDL2 front end): W/S or Up/Down walk, A/D
strafe, Left/Right arrows or Q/E turn, Shift runs, Esc quits. The
window is the 640x400 framebuffer scaled to 1280x800.

## Build and run

### Linux, headless tools (no dependencies)

```
make            # builds wadtool and headless (and doom_sdl if SDL2 dev files exist)
make frames     # renders the scripted frame set into frames/
./wadtool assets/freedoom2.wad textures | head
./headless assets/freedoom2.wad levels/level1.txt levels/walk1.txt frames
```

Headless scripts (`levels/walk1.txt`, `levels/sprites1.txt`,
`levels/walk2.txt`) use one command per line: `snap NAME`,
`turn DEG`, `face DEG`, `fwd D`, `back D`, `left D`, `right D`,
`pos X Y`. Distances are in cells, angles in degrees, 0 faces east,
positive turns right.

### Linux, interactive

```
sudo apt install libsdl2-dev
make doom_sdl
./doom_sdl assets/freedoom2.wad levels/level1.txt
```

### Windows (JD's PC), MinGW

Headless tools, with any MinGW gcc (no libraries needed):

```
gcc -O2 -std=gnu11 -o headless.exe src\headless.c src\wad.c src\level.c src\engine.c src\img.c src\pngw.c -lm
gcc -O2 -std=gnu11 -o wadtool.exe  src\wadtool.c  src\wad.c src\img.c src\pngw.c -lm
```

Interactive: install MSYS2, then `pacman -S mingw-w64-x86_64-SDL2`
(or unpack the SDL2 mingw SDK from libsdl.org), then:

```
gcc -O2 -std=gnu11 -o doom_sdl.exe src\sdl_main.c src\wad.c src\level.c src\engine.c src\img.c src\pngw.c -lmingw32 -lSDL2main -lSDL2 -lm
```

Put `SDL2.dll` next to `doom_sdl.exe`, then:

```
doom_sdl.exe assets\freedoom2.wad levels\level1.txt
```

### What JD needs to do on his PC to walk around in it

1. Copy or clone this `proto/` directory (it is self-contained,
   assets included).
2. Build `doom_sdl` as above (the only dependency is SDL2).
3. Run it with the WAD and a level from `levels/`. Walk with W/S,
   strafe with A/D, turn with the arrow keys.

## Verification (all run 2026-12-04, after the code review fixes)

- **Asset integrity**: zip SHA-256 matches the project-signed
  checksum (above). WAD parses: 3,610 lumps, 963 textures.
- **Decoder correctness, visual**: composited STARTAN3 (brown tech
  panels), BIGDOOR2 (metal door), COMPBLUE, TEKWALL4 and decoded
  TROOA1 (imp, 48x60, 1,604 opaque pixels) were written to PNG and
  eyeballed; all correct, transparency where expected.
- **Scripted walk**: `walk1.txt` drives level 1 from the start cell
  east down the corridor, south, and up to the locked door;
  positions after each command landed exactly as scripted. Frames
  in `frames/`: f01 start, f02 corridor, f03 south turn, f04 south
  hall, f05 door close, f06 door far, f07 door close-up (0.3 cells
  from the door face), g01 to g03 for level 2, s01 and s02 for the
  sprite shots.
- **Determinism**: two full headless runs of the walk script
  produce byte-identical PNGs (SHA-256 lists compared, no diffs).
  The ASan build and the release build also agree byte for byte on
  the same code. (Byte identity is guaranteed for repeated runs of
  the same build; across machines it also depends on libm trig
  agreeing in the last bit, which is likely but not promised.)
- **Texture selection**: the same viewpoint rendered with
  `@wall STARTAN3` and `@wall COMPBLUE` differs completely
  (SHA-256 `194718c3...` vs `3dd1ad1f...`), and the door texture is
  unmistakably distinct from both wall textures in f05 and g03.
- **Sprite occlusion, measured**: diffing sprite renders against
  the no-enemy control level counts 62,350 sprite pixels in the
  frontal view (s01) and 15,554 in the diagonal view (s02), where
  the wall cell (2,5) covers the sprite's left side: strictly
  between zero and full, so the per-column depth buffer occludes
  correctly, and s02 shows it visually.
- **Sanitizers**: the full tool suite and all three scripts run
  clean under AddressSanitizer and UndefinedBehaviorSanitizer.
- **Malformed inputs** (all under ASan/UBSan, no crashes, clean
  exit codes): WAD truncated to 1 KB and to 400 KB, 200 random
  bytes, a WAD header claiming 2,000,000,000 lumps, a directory
  offset past end of file, a TEXTURE1 with a corrupted texture
  definition offset and patch count (degrades gracefully, still
  renders), an empty level file, a header-only level, a junk level,
  a script with `fwd 1e9`, `turn 1e9` and a teleport outside the
  grid, and a nonsense framebuffer resolution.
- **SDL2 front end, bench status**: the SDL2 runtime library is
  installed on this bench but the development package
  (libsdl2-dev) could not be fetched; the bench's package mirror
  is extremely slow and several attempts timed out or could not
  locate the package. The front end was therefore compiled here
  against a minimal local declaration header (kept outside this
  directory, not shipped) and run against the real installed SDL2
  runtime under the dummy video driver: `doom_sdl assets/freedoom2.wad
  levels/level1.txt --test 120` printed `sdl test ok (120 frames)`
  and exited 0, exercising window, renderer, texture upload and
  the render loop end to end. It has NOT been compiled against the
  official SDL2 SDK headers on this bench; the first canonical
  SDK build is the one on JD's PC, using the instructions above.
  The Makefile builds `doom_sdl` automatically wherever pkg-config
  finds SDL2.

## Code review (ordered by JD, Dec 4, 2026: quality over speed)

After the build worked, the source was re-read end to end as a
reviewer, hunting memory safety and correctness in the WAD
directory handling, lump size validation, texture compositing,
patch/post decoding, DDA edge cases, sprite projection, palette
indexing and malformed file handling. Everything below was fixed,
rebuilt, and the full verification above was re-run afterwards.

Found and fixed:

1. **Wall texture sampling offset bug (correctness, the big one).**
   When a wall slice is taller than the screen (perpendicular
   distance under 1 cell, so the slice's top is off-screen), the
   texture coordinate started at the top of the texture instead of
   partway down it. Close walls showed the wrong band of the
   texture. This was not hypothetical: it affected the edge columns
   of seven of the thirteen fixture frames (any frame with a wall
   face half a cell away at the frame edge). Fixed by starting the
   sample at the first visible row; frame f07 (0.3 cells from the
   door) now shows the door's center band at screen center, and
   frames whose geometry never triggers the case (f03 to f06) are
   pixel-identical before and after the fix.
2. **WAD directory was trusted blindly.** The header's lump count
   and directory offset were used without checking them against
   the file size, and individual lump offsets and sizes were never
   validated, so a malformed WAD could send every decoder out of
   bounds. The loader now validates the directory fits in the file
   and clamps every lump to the file before any decoder sees it.
3. **Picture decoder read its column offset table unchecked.** A
   picture claiming a large width in a small lump would read past
   the lump. The decoder now requires the offset table to fit.
4. **Texture compositor trusted the patch list and PNAMES.** A
   texture definition claiming more patches than its lump holds,
   or a PNAMES count beyond its lump, would read out of bounds.
   Both are now clamped to their lumps.
5. **Door texture fallback could yield an empty texture.** If the
   door texture and both fallbacks failed, the scene builder
   succeeded with a zero-height door texture and the renderer
   would divide by its height (zero). The builder now fails
   cleanly instead.
6. **Sprite texture coordinates used int arithmetic** in two
   places where extreme close-ups of a large sprite could
   overflow; both now compute in long.
7. **DDA loop had no iteration cap.** Out-of-bounds cells read as
   walls, so termination was already guaranteed, but a hard cap
   (8,192 steps, far beyond any real grid diagonal here) now
   backstops it.
8. **Walk commands were unbounded.** A script value like
   `fwd 1e9` would substep effectively forever. Single walk
   commands are now clamped to 64 cells.
9. **PNG writer produced an invalid stream for a zero-byte
   image** (no final deflate block). It now emits the required
   empty final block. (Not reachable from the front ends, which
   validate resolution, but the writer is now correct standalone.)
10. **Level loader allocation checks.** Row string allocations
    were unchecked and two error paths leaked the row array; both
    cleaned up.
11. **Headless resolution is validated** (16 to 8192 per axis)
    instead of trusting argv.

Checked and found sound, no change: post decoding reads are
guarded byte by byte against the lump end; palette and COLORMAP
indexing is clamped in `wad_shade`; the sprite projection's
inverse determinant cannot be zero for a unit facing vector
(it equals the negative tangent factor); sprite screen rectangles
are clipped before any pixel is written; movement collision tests
the destination box only, axis separated, and out-of-bounds cells
are solid, so the player cannot leave the grid or tunnel at walk
speeds (max step per substep is about 0.013 cells).

Consciously left as known limits: see the next section.

## Honest limits

- **Doors do not open.** `D` cells are solid and textured as doors.
  Key pickup and door opening are the obvious next game-logic step;
  the level semantics and the verifier already carry the key/door
  relationship.
- **One enemy frame.** Enemies render as the `A1` front frame
  only: no rotations, no animation, no AI, no combat. The medikit
  and keycard sprites share the same single-frame treatment.
- **The exit cell has no 3D marker yet.** `X` is plain floor in the
  render. A sign texture on an adjacent wall or a floor marker is
  future work.
- **Floors and ceilings are flat colors**, taken as the average
  color of real WAD flats (FLOOR4_8 family for the floor, CEIL3_5
  family for the ceiling, with constant fallbacks) plus a mild
  fixed vertical gradient. No floor casting in this prototype.
- **Sprite vertical anchoring is approximate**: sprites stand on
  the floor line with height scaled from the picture height
  relative to a 64-unit wall; the picture's own top offset is not
  applied. At the distances in the fixture levels this reads
  correctly; extreme close-ups can drift a few pixels.
- **Texture vertical alignment** treats every texture as full wall
  height, so a short texture (DOOR1 at 72 units, for example)
  stretches to fill the wall. The defaults use 128-tall textures,
  where this is exact.
- **Level loader line buffer is 511 characters**, ample for the
  lab's grids; a wider level would need a bigger buffer. Level
  files with no valid grid are rejected with an error.
- **No sound, no saving, no menus.** This is a walk-around
  prototype: the pipeline from selected art to a playable view is
  the deliverable.
- Performance: a 640x400 frame renders in well under a tenth of a
  second on this shared bench CPU, single threaded, so the SDL2
  front end is comfortably real time at this resolution.

## Frame inventory (frames/)

| Frame | What it shows |
|-------|---------------|
| f01_start | Level 1 start, facing east, STARTAN3 corridor |
| f01_start_compblue | Same viewpoint, `@wall COMPBLUE` |
| f02_corridor | Advanced 2.4 cells east |
| f03_south_turn | Turned south at the corridor end |
| f04_south_hall | Advanced south, key room side |
| f05_door_close | Facing the locked door, 1.1 cells out |
| f06_door_far | The door from 2.3 cells, wall context visible |
| f07_door_closeup | 0.3 cells from the door face (review fix proof) |
| g01_start | Level 2 start, TEKWALL4 |
| g02_south_room | Level 2 facing south, enemy across the room |
| g03_door_south | Level 2 door from its south side |
| s01_enemy_front | Imp billboard, frontal, medikit behind right |
| s02_enemy_occluded | Imp partly behind the wall corner |

Final frame hashes (SHA-256, first 16 hex digits):
f01 194718c3d20bc000, f01_compblue 3dd1ad1f0ad4510c,
f02 08af81e55367b84d, f03 8bab24583ef99629, f04 d42057b78181b49a,
f05 997832f203c695f2, f06 fbb0936e5606fcc6, f07 7f9a61ae066ab169,
g01 7a4360df608abb3d, g02 f3a54ae7c4c66009, g03 814928811aad94a5,
s01 43dc4cfe5be55683, s02 c4fbe80a8c6a7cdb.

## Layout

```
proto/
  PROTO.md          this file
  Makefile
  assets/           Freedoom 0.13.0 zip, freedoom2.wad, license, credits, checksums
  src/              all C source
  levels/           palette-headed levels and movement scripts
  frames/           rendered verification frames
  wadtool, headless built binaries (Linux x86-64)
```

The Glimmer generation run in `../runs/` and the ASCII raycaster
in `../raycast/` were not touched by this work.
