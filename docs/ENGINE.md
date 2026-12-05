# NanoTensor Doom: Infinite, Engine Documentation

This document describes the whole machine: what NanoTensor Doom:
Infinite is, how its parts fit together, how each part works, what
has actually been measured, and what its limits are. It is written
so that someone who has just cloned the repository can understand
the system end to end and then build it, generate levels with it,
verify them, and play them.

Companion documents, each covering one part in full detail:

- `ENCODING.md`: the level format specification.
- `Doom-Infinite-Exploration-2026-12-04.md`: the first exploration
  memo, with the Glimmer probe design, execution history, and the
  collection addendum recording the probe's final results.
- `gen/GEN.md`: the random level generator.
- `raycast/RAYCAST.md`: the character raycaster.
- `proto/PROTO.md`: the textured playable prototype, including its
  code review record and frame inventory.
- `RUNS.md`: how generation runs are collected and graded.

Everything in this project is pure C at runtime (libc, and libm
where noted), and there are no third-party libraries anywhere:
the interactive windows are our own platform layer on OS-native
APIs only (Win32 on Windows, Xlib on Linux).

## 1. Overview and vision

The idea: a language model dreams Doom-like levels, endlessly. Not
levels as decoration, and not levels by opinion. Every level the
system produces must have structure: a player start, a key, a
locked door that needs the key, and an exit behind the door. And
structure is not judged by eye. It is settled by a small
deterministic program that proves, by breadth-first search, that
the level can actually be completed.

The pipeline has three steps, and the whole project is organized
around them:

1. **Generate.** Something produces a level in a strict text
   encoding. Today that something is a seeded procedural generator.
   The goal is a language model (Muse Glimmer, packed and run by
   NanoTensor) producing levels in the same encoding.
2. **Verify.** A deterministic verifier proves the level is
   structurally complete and solvable before it is allowed to
   count. A level that fails is discarded, with a named reason.
3. **Play.** Verified levels are rendered and walked: in
   characters, by a 320 by 240 ASCII raycaster, and in textures,
   by a walkable first-person prototype using Freedoom assets.

Why this shape matters: "a good level" is usually a matter of
taste. Here the core of it (structure and solvability) is a
decidable property, checked the same way every time, by code that
has no opinion. That is what makes the model's side of the project
honest work instead of hope: when Glimmer generates levels, her
output is graded by proof, and a level fuzzer built on the same
rules can manufacture unlimited verified training examples, so
structure becomes a property of every training example rather than
a hope about the model.

Project status, stated plainly (December 4, 2026):

- The encoding, the verifier, the procedural generator, both
  renderers, and the playable prototype are built, tested, and
  code reviewed. Results are in the companion documents.
- The prototype's gameplay loop is complete and endless: key
  and door, pickups and health, contact damage, death and
  reset, and level chaining through the generator, with a
  headless solve mode that proves the loop in the engine
  (section 7).
- The model probe has run. Zero-shot, Glimmer began producing the
  level format correctly and then hit the generation token cap, so
  the one completed sample is a format-correct fragment, not a
  finished level. No completed model-generated level exists yet.
- No training has been done. Teaching the model the format and
  the solvability contract by fine-tuning on verified levels is
  the planned next stage, and the procedural generator in this
  repository is exactly the machine that can manufacture that
  training corpus.

## 2. The pipeline

```
                        +----------------------+
   seed / prompt -----> |      GENERATOR       |
                        |  doom_gen (today)    |
                        |  Glimmer (the goal)  |
                        +----------+-----------+
                                   | level text
                                   v
                        +----------------------+
                        |      VERIFIER        |
                        |  doom_verify.c       |
                        |  structure counts +  |
                        |  two-phase BFS       |
                        +----+-------------+---+
                             |             |
                       PASS  |             |  FAIL (named reason)
                             v             v
                        +----------+    discarded
                        |  PLAY    |
                        +----+-----+
                             |
              +--------------+---------------+
              v                              v
   +---------------------+        +------------------------+
   |  CHARACTER RAYCAST  |        |  TEXTURED PROTOTYPE    |
   |  raycast/raycast.c  |        |  proto/ (WAD textures, |
   |  320x240 ASCII      |        |  sprites, walkable)    |
   +---------------------+        +------------------------+
```

Every arrow is a file in the level encoding (section 3). Every
box is deterministic: the same input produces the same output,
byte for byte (section 9).

## 3. The level encoding

A level is a rectangular ASCII grid, one character per cell, rows
separated by newlines. The current contract is 10 rows by 10
columns. The verifier accepts any rectangular grid of at least 4
rows with equal row lengths, up to 64 by 64, so larger grids need
no format change. The procedural generator emits grids from 10x10
to 16x16.

| Char | Meaning |
|------|---------|
| `#` | wall (impassable) |
| `.` | floor |
| `S` | player start (exactly one) |
| `X` | exit (exactly one) |
| `K` | key (at least one) |
| `D` | locked door: impassable until the key is reached, passable after |
| `E` | enemy (optional; counts as passable floor for solvability) |
| `H` | health (optional; counts as passable floor for solvability) |
| `A` | ammo box (optional; counts as passable floor for solvability) |
| `R` | armor (optional; counts as passable floor for solvability) |

Solvability semantics, deliberately simple and Doom-like:

- Movement is 4-way (up, down, left, right).
- One key type opens every locked door.
- Enemies, health, ammo and armor do not block completion: a
  level is completable with enemies alive and pickups
  uncollected.
- A level is solvable when (a) some key is reachable from `S`
  without crossing a `D`, and (b) the exit is reachable from `S`
  once doors count as passable.

Why single ASCII characters: no multi-character tokens can
misalign, and a strict parser can reject anything else. There is
also a generation economy to it. Runs of `#` and `.` merge heavily
under Glimmer's BPE tokenizer, so a full 10x10 level is cheap for
a model to emit: the two hand-made reference levels in this
repository tokenize to 52 and 37 tokens, measured with the NTSE
engine's own tokenizer, BOS excluded.

Reference level (`level_valid_1.txt`, verifier PASS):

```
##########
#S...#...#
#....#.#.#
#.K..D..X#
#....#...#
#.#..#.#.#
#.E..#...#
#..H.#...#
#....#...#
##########
```

The wall column at x=5 makes the locked door the only way from
the start side to the exit side, and the key sits on the start
side.

Levels for the textured prototype may carry up to three optional
header lines before the grid, selecting art by name (section 7):

```
@wall STARTAN3
@door BIGDOOR2
@enemy TROO
```

The full specification is `ENCODING.md`.

## 4. The verifier

`doom_verify.c` (repo root; also linked into the generator as an
internal copy). Pure C, libc only. Build:

```
cc -O2 -std=gnu11 -o doom_verify doom_verify.c
```

The verifier reads a file and extracts the first maximal run of
at least 4 equal-length symbol-only rows. That extraction rule is
what lets it grade raw model output with prose around the grid:
the grid is found, not assumed.

Checks, in order:

1. **Structure.** Exactly one `S`, exactly one `X`, at least one
   `K`, at least one `D`. Named failures: PARSE_NO_GRID,
   NO_START, MULTI_START, NO_EXIT, MULTI_EXIT, NO_KEY, NO_DOOR.
2. **Solvability, phase 1.** Breadth-first search from `S` with
   doors treated as walls. Some key must be reachable, else FAIL
   KEY_LOCKED_AWAY.
3. **Solvability, phase 2.** Breadth-first search from `S` with
   doors treated as floor (key in hand). The exit must be
   reachable, else FAIL EXIT_UNREACHABLE.
4. **Load-bearing note.** If the exit is also reachable in phase
   1, the level still passes, but the verifier prints a note that
   the door is not load-bearing: the lock can be bypassed on
   foot. The procedural generator treats that note as a failure
   for its own output (section 5); the verifier itself reports it
   as information.

Self-tests shipped as fixtures, all behaving as expected:

```
./doom_verify level_valid_1.txt            # PASS
./doom_verify level_valid_2.txt            # PASS
./doom_verify level_broken_nokey.txt       # FAIL NO_KEY
./doom_verify level_broken_keybehind.txt   # FAIL KEY_LOCKED_AWAY
./doom_verify level_broken_exitwalled.txt  # FAIL EXIT_UNREACHABLE
```

### Failure taxonomy for grading model output

The exploration memo defines verdict classes for generation
samples. A sample can carry several:

- **PARSE**: no extractable grid in the output.
- **STRUCTURE**: a grid exists but fails a count check, or rows
  have unequal length.
- **SOLVABILITY**: structure passes but the BFS fails, or the
  level passes with the door-not-load-bearing note (a soft
  structural failure: the lock is decoration).
- **ECHO**: the output reproduces the prompt's example level
  instead of generating a new one.
- **INFRA**: no output at all because the run was killed by the
  machine or runtime, not by the model. This class exists on
  purpose: without it, killed runs would silently masquerade as
  model failures. Infrastructure is graded separately from the
  model, always.

## 5. The procedural generator

`gen/`: the core lives in `genlib.c` and `genlib.h` (PRNG,
construction, verification gate, palette tables), with
`doom_gen.c` as the batch command line over it. Pure C, libc
only, no floating point, no `rand()`, no time seeds. This is
the generator that works today, and the machine that can
manufacture verified training data for the model tomorrow. The
game links the same library and calls it at run time for the
next level (section 7), with the same stream discipline, so a
level produced in game is byte-identical to the same (seed,
index) produced by the batch tool.

### The guarantee

Every emitted level is split by one complete wall spine whose
only gap is the locked door, with the key on the start side and
the exit behind the door, and the finished file is re-read from
disk and re-verified before the generator will call it done.

### Determinism: splitmix64

The PRNG is splitmix64, implemented in the source in pure uint64
arithmetic, so the stream is identical on every platform.
`rand_below` is rejection sampled (no modulo bias, still fully
deterministic). Level `i` of a batch runs on a stream seeded
only from (master seed, i), with one warm-up draw. A discarded
attempt continues that level's own stream and can never shift
any other level. Same seed and flags produce byte-identical
files, anywhere.

### Construction: spine and clutter

Generation works in a canonical orientation (vertical spine),
then transposes half the levels (the stream's choice) so batches
contain both orientations.

1. Border walls, open interior.
2. One spine: a full interior column of `#`, placed so both
   regions are at least two columns wide. One spine cell,
   chosen by the stream, becomes `D`. Because the spine plus
   the border is a closed barrier and `D` is its only gap, the
   door is the only passage between the regions by
   construction, not by inspection.
3. Clutter: each region independently gets wall cells totaling
   8 to 16 percent of its area. A tentative wall is kept only
   if a flood fill proves every open cell of the region is
   still reachable afterwards; otherwise it is reverted. The
   two doorstep cells beside the door are never walled, so the
   door always opens onto open floor on both sides.
4. Placement: the regions' open floor cells are collected,
   shuffled on the stream, and dealt out: `S` and `K` from the
   start region, `X` from the exit region, then enemies `E`
   (2 to 5, up to 7 on the largest grids) and health `H`
   (1 to 3) from the remaining floor of both regions.

Sizes: width and height are drawn per level from 10 to 16, or
fixed with `--size WxH`.

### Layout families and secrets (Phase D)

The construction above is the SPINE family. Since Phase D
(December 4, 2026) the generator draws one of three families
per level from the level stream, all sharing the same spine,
door, and gate:

- **LOOP**: a ring corridor around a solid core on the start
  side (two routes around the core; a carved chamber inside
  the core when it is at least 3x3). The ring never crosses
  the spine, so both directions still end at the one door.
- **ROOMS**: the interior starts solid; two or three rooms
  are carved on the start side and one or two on the exit
  side, joined by corridors, with the key in a side room and
  the exit in the far room.

LOOP and ROOMS attempts must additionally prove that every
open cell is reachable from the start with doors open. After
the gates, a 3-in-5 roll may carve a secret nook (one to
three cells, new `*` floor symbol) into rock that provably
surrounds it on all sides but the entrance, with a bonus
pickup in the deepest cell; the secreted grid is gated again
before it counts. Full construction detail and the Phase D
measurements are in `gen/GEN.md`; the headline numbers: 400
stress levels across the families, 400 PASS, 0 FAIL, 0
door-bypassable, and the 300-level batch byte-identical on
regeneration.

### Palette selection

Each level draws its `@wall`, `@door`, and `@enemy` names from
fixed tables in the source: 32 wall textures, 10 door textures,
13 enemy sprite prefixes. Every entry was verified against the
wadtool inventory of the prototype's Freedoom 0.13.0
freedoom2.wad, and every wall and door pick is 128 units tall,
the height the prototype renderer treats exactly.

### The verification gate

Two independent checks stand between an attempt and a file:

1. **Pre-write, in memory.** The generator's internal copy of
   the verifier logic runs the structure counts and both BFS
   phases, plus one stricter rule of its own: the exit must NOT
   be reachable with doors locked, so the door is load-bearing.
   A failed attempt is discarded and generation retries on the
   same stream, bounded by `--max-tries` (default 1000). If the
   bound is ever exhausted, the batch aborts with an error
   rather than emitting anything unverified.
2. **Post-write, on the final bytes.** The file is re-read from
   disk, its grid extracted exactly the way `doom_verify`
   extracts it, and the same checks run again. A post-write
   failure deletes the file and aborts the batch. The gate
   covers the bytes, not the intention.

### Usage and measured results

```
cc -O2 -std=gnu11 -o doom_gen doom_gen.c genlib.c
./doom_gen --seed 1337 --count 24 --outdir levels
./doom_gen --seed 42 --count 1 --size 16x16 --outdir levels
```

Files are named `gen_s<seed>_i<index>_<W>x<H>.txt`.

Measured on December 4, 2026 (post-review build):

- Deliverable batch (in `gen/levels/`): seed 1337, 24 requested,
  24 produced, 24 attempts, 0 discards. Sizes spread across the
  full 10x10 to 16x16 range.
- Stress batch: seed 777, 200 levels, 200 attempts, 0 discards.
  The standalone `doom_verify` binary, run externally over every
  level as a cross-check, agreed everywhere: 200 PASS, 0 FAIL,
  0 door-bypassable. The final batch scored the same: 24 PASS,
  0 FAIL, 0 door-bypassable.
- Determinism proof: seed 1337, count 24, generated twice into
  separate directories: all 24 files byte-identical (SHA-256
  lists compared, no differences).
- A 60-level batch under AddressSanitizer and
  UndefinedBehaviorSanitizer ran clean.

The code review history matters here, because it shows the gate
working. The first build let clutter wall the cell beside the
door, sealing the exit region even though both regions were
internally connected. Two of the first six levels were discarded
with EXIT_UNREACHABLE: the verifier gate caught what the
construction missed. Doorstep cells are protected now, and the
200-level stress batch needed zero discards after the fix. Full
detail in `gen/GEN.md`.

## 6. The character raycaster

`raycast/raycast.c`. Pure C, libc and libm only. A first-person
grid raycaster in the Wolfenstein tradition that renders a level
as text: 320 character columns by 240 character rows.

Build and usage:

```
cc -O2 -std=gnu11 -o raycast raycast.c -lm
./raycast LEVELFILE ANGLE_DEG OUT_TXT OUT_PPM
```

The angle is a compass in map coordinates (0 east, 90 south, 180
west, 270 north) and the camera stands at the center of the
level's `S` cell. The level loader reuses the verifier's
extraction rule, so bare fixtures and raw model output both load.

The render-resolution decision, stated once so nobody has to
guess: generation stays on the small grid (a level is 37 to 52
tokens), and 320x240 is the RENDER resolution, not a generation
size. The renderer already handles any grid up to 64x64; a bigger
generated grid is a token-budget question, not a renderer
question.

How it renders:

- **DDA traversal.** Per column, compute the ray through the
  camera plane (plane half-length 0.66, field of view about
  66.8 degrees), then step cell to cell with the classic Digital
  Differential Analyzer, always crossing whichever grid boundary
  is nearest next, until a solid cell is entered. Solid means
  `#` or `D`; out of bounds counts as wall.
- **Fisheye correction.** Wall slice height uses the
  perpendicular distance (the DDA side distance minus one delta
  step), so flat walls render flat.
- **Shading.** Wall glyphs come from a six-band distance ramp
  (`@ # * + = -`, near to far). Faces perpendicular to the Y
  axis shade one band darker than faces perpendicular to the X
  axis, which is what makes corners and corridor turns legible.
- **The door is never drawn with wall glyphs.** Door columns use
  `D` when near (perpendicular distance under 4) and `d` when
  far, so the door survives the shading system as its own
  readable thing. In the raster output it is amber (bright near,
  dark far) against gray walls. Ceiling cells are blank, floor
  cells are `.`. The raster maps each character cell to a 4x4
  pixel block (1280x960).

Determinism: the renderer is a pure function of level plus
angle: no clock, no random source, no environment input. All
four shipped views (both fixtures, east and south) were rendered
twice into separate directories and compared with SHA-256: every
text frame and every raster is byte-identical across runs.
Hashes are recorded in `raycast/RAYCAST.md`.

Honest limits of this renderer: sprites are out (exit, key,
enemy, and health cells are treated as open floor and are not
projected; that is what the textured prototype adds). Walls are
flat glyph bands, and banding is visible on grazing-angle walls:
that is the distance ramp doing its job, not an artifact.

## 7. The textured prototype

`proto/`. The walkable build: the same grid levels, rendered
with real Doom-format textures and sprites from Freedoom, with
movement, collision and deterministic combat, in three front
ends (headless, Win32, X11). Everything runtime is pure C. The
headless tools need nothing but libc and libm: even the PNG
encoder is hand rolled (stored-block zlib streams), so the
headless build has zero library dependencies beyond the C
runtime. The interactive front ends are our own platform layer
on OS-native APIs only; there are no third-party libraries
anywhere in the project.

| File | Role |
|------|------|
| `src/wad.c`, `src/wad.h` | WAD reader: directory lookup, PLAYPAL, COLORMAP, Doom picture (patch) decoding, TEXTURE1/PNAMES texture compositing, flat color averaging |
| `src/level.c`, `src/level.h` | Grid level loader (file and in-memory) with the optional `@wall` / `@door` / `@enemy` palette header |
| `src/engine.c`, `src/engine.h` | Scene build, DDA texture-mapped raycaster with COLORMAP distance shading, billboard sprites with per-column depth occlusion, player movement with circle collision |
| `src/game.c`, `src/game.h` | The gameplay loop: fixed-step ticks, key and door logic, pickups, contact damage with per-enemy cooldowns, death and reset, exit handling, endless chaining through the generator library |
| `src/headless.c` | Test and capture front ends in one: scripted frames, `--solve` (BFS-driven end-to-end play of generated level chains), `--looptest` (damage, heal, death and solve proof on a fixture), `--demo` (solver playthrough capture), `--combattest` (the Phase C combat battery) |
| `src/win32_main.c` | Interactive front end for Windows: Win32 window, DIB blit, keyboard polling, performance-counter timing; OS libraries only |
| `src/x11_main.c` | Interactive front end for Linux: Xlib window, keymap polling, software-scaled blit; the OS-shipped libX11 only |
| `src/hud.c`, `src/hud.h` | The framebuffer HUD shared by both interactive front ends |
| `src/wadtool.c` | WAD inspection tool: info, texture/flat/sprite listings, texture and picture decoding tests to PNG |
| `src/pngw.c`, `src/img.c` | Self-contained PNG writer and RGB framebuffer |

### Assets: Freedoom 0.13.0

The prototype's art comes from the Freedoom project's official
0.13.0 release (GitHub, `freedoom/freedoom` releases), the
current stable release as of December 4, 2026. The zip's SHA-256
matches the project's own PGP-signed checksum file, kept at
`proto/assets/freedoom-0.13.0-CHECKSUM`. Freedoom assets are
under a BSD-style license (free use, redistribution and
modification with attribution); the full text is at
`proto/assets/LICENSE-FREEDOOM.txt` and contributor credits at
`proto/assets/CREDITS.txt`. No id Software assets are used
anywhere. Measured inventory of `freedoom2.wad`: 3,610 lumps,
963 wall textures, 34 COLORMAP light levels.

### The WAD reader

`src/wad.c` parses the WAD directory, then provides everything
the renderer needs from the classic formats:

- **PLAYPAL**: the 14-palette color table; palette 0 is the
  normal play palette used for all rendering.
- **COLORMAP**: the 34-level light diminishing table. Distance
  shading is done the Doom way, by mapping palette indices
  through a COLORMAP level chosen by depth, not by scaling RGB.
- **Doom pictures (patches)**: the column/post picture format is
  decoded into RGBA images; this is the format of every sprite
  and every texture patch.
- **TEXTURE1 and PNAMES compositing**: a wall texture in Doom is
  not a stored image. TEXTURE1 defines each texture as a canvas
  plus a list of patches (named in PNAMES) drawn at offsets.
  The reader composites them into a single image on demand, the
  classic construction, which is what makes the whole 963-texture
  library available from the one WAD file.
- **Flats**: floor and ceiling colors are the average colors of
  real WAD flats (FLOOR4_8 family for the floor, CEIL3_5 family
  for the ceiling, with constant fallbacks), plus a mild fixed
  vertical gradient. There is no floor casting in this
  prototype.

The loader validates the directory against the file size and
clamps every lump to the file before any decoder sees it, and
the picture decoder and texture compositor clamp their internal
tables to their lumps. Malformed WADs degrade or are rejected
cleanly (section 7, verification).

### Palette selection by name

The grid format is unchanged. A level may carry up to three
header lines before the grid (see section 3). `@wall` names a
TEXTURE1 texture used for every `#` cell, `@door` names the
texture for every `D` cell, and `@enemy` names a sprite prefix
whose `A1` front frame is used for every `E` cell. Defaults when
a line is absent: STARTAN3, BIGDOOR2, TROO. A name that does not
resolve in the WAD prints a warning and falls back (the door
falls back to the wall texture), so a bad selection degrades
visibly instead of crashing.

Fixed assignments, chosen because they read well at distance:
`K` renders as the blue keycard sprite BKEYA0, `H` as the
medikit MEDIA0. `X` has no sprite in this prototype (known
limits, section 10).

Worked examples in `proto/levels/`: `level1.txt` (STARTAN3
walls, BIGDOOR2 door, TROO imp), `level1_compblue.txt` (the
identical grid with `@wall COMPBLUE`: same geometry, a
completely different room), `level1_noenemy.txt` (the sprite
occlusion control), and `level2.txt` (TEKWALL4 walls, POSS
zombieman).

### The renderer

Two renderers share the game, behind one seam. The default
is the true-3D polygon renderer (`src/render3d.c`): textured
quads, perspective-correct, a per-pixel depth buffer,
textured floor and ceiling flats, yaw and pitch freelook,
and billboards drawn from the game's live entities. The DDA
raycaster below stays selectable (`--raycast` in every front
end) for A/B comparison and takes any level the 3D scene
cannot serve. The exit is a teleporter pad in both: the
WAD's GATE flat on the exit cell's floor, the 3D renderer's
raised on a low rim, the raycaster's floor-cast with the
sprites' depth test.

The raycaster itself is the same DDA discipline as the
character raycaster, extended:

- One ray per screen column; the exact wall hit position gives
  the texture column, sampled from the composited texture.
- Distance shading by COLORMAP level, the classic table lookup.
- Sprites are billboards projected into the same view, tested
  against a per-column depth buffer filled by the wall pass, so
  a sprite is correctly hidden where a wall corner crosses in
  front of it. Occlusion was measured, not eyeballed: diffing
  sprite renders against the no-enemy control level counts
  62,350 sprite pixels in the frontal view and 15,554 in the
  diagonal view where a wall cell covers the sprite's left side,
  strictly between zero and full.
- The framebuffer is 640x400, scaled to 1280x800 in the
  interactive windows.

### Movement and collision

Position and facing angle; walk 3.2 cells per second (5.4
running); circle collision with radius 0.2 cells, axis separated
so the player slides along walls. Collision tests the
destination box only, and out-of-bounds cells are solid, so the
player cannot leave the grid or tunnel at walk speeds (maximum
step per substep is about 0.013 cells).

### The gameplay loop

On top of movement sits the game (`src/game.c`), advancing in
fixed steps of 1/256 s (256 ticks per second). No wall clock and no randomness anywhere
in the loop; all timing is in ticks, and every tick-counted
constant is derived from a duration in seconds.

- Walking onto the key cell picks up the key. A locked door
  blocks movement until then; with the key, moving into the
  door opens it, permanently for that level. An opened door
  renders as a raised leaf: the top quarter of the door texture
  hanging at the top of the doorway, open passage beneath.
- Health starts at 100 and persists across levels. A medikit
  restores 25, up to 100, and is consumed only when it would
  actually heal (at full health the player walks past and
  leaves it, the classic rule).
- Enemies are static sprites, but contact (centers within 0.5
  cells) deals 10 damage, with a per-enemy cooldown of 256
  ticks: one hit per second from the same enemy, exactly.
- Death restores health to 100, resets the current level to
  its pristine state, and is counted.
- The exit completes the level when the player's position
  comes within 0.30 cells of the exit cell's center: the
  teleporter pad is a place to stand on, not a tripwire at
  its edge, so entering the cell (center still 0.5 away) or
  grazing its corner (about 0.71 away) does not fire it. In seed mode
  (`doom_win <wad> --seed N`, or `doom_x11`) the game
  generates the next level from the next generator index,
  through the same genlib core and stream discipline as the
  batch tool, re-verifies the parsed grid with the strict
  verifier before play, and goes on forever. A candidate that
  somehow failed verification would be skipped and logged,
  never played.

Combat (Phase C, later the same day) adds the other half of
the loop, on the same fixed ticks and the same determinism:

- The player carries a hitscan pistol: 10 damage per hit, 15
  ticks between shots, 1 ammo per shot from a pool starting at
  50 (cap 200). A shot resolves along the facing through a
  dedicated grid DDA (the same traversal the renderer uses, so
  the wall a shot stops at is the wall at the center column);
  the nearest enemy whose center passes within 0.5 cells of
  the ray, in front of the wall, takes the hit. Firing empty
  reports a dry fire and nothing else.
- Enemies have 30 health. On ticks 30, 60, 90, ... of a level,
  an enemy with line of sight to the player (grid DDA, at most
  8 cells) steps one cell toward the player along a BFS path
  (ties broken by the fixed neighbor order east, west, south,
  north); without sight or a path it holds. A shot enemy at 0
  health dies and is removed.
- Two dressing cells join the encoding: `A` (ammo box, +20
  ammo) and `R` (armor, +50 up to 100), both consumed only
  when they would actually add, like the medikit. Armor
  absorbs half of every contact hit, rounding down, and
  depletes by what it absorbed. The generator sprinkles `A`
  modestly and `R` rarely; every verifier counts them as open
  floor.
- Generation lookahead: the next chain level is produced and
  verified when the current one starts, so the exit transition
  never waits on the generator. Production stays synchronous
  and deterministic; only its timing moved.

The interactive front ends run the game on the Timing
Handshake pattern: input is sampled at the beginning of the
main loop and again at the end of it, and latched; the sim
consumes only the latch in fixed 1/256 s ticks from an
accumulator, however the frames arrive; and the renderer
samples the latest committed sim state at 30 fps on its own
clock, never feeding back into the sim. The HUD is Doom's
classic status bar drawn from the WAD's own ST* lumps: the
hero's face (bloodier as health falls, grimacing on a fresh
hit), tall red numerals for health, armor and ammo, the key
icon, level and deaths in small print, and a build stamp
along the bar's bottom edge naming the game, the renderer,
the sim rate and the build. A WAD without the ST* lumps
falls back to a drawn bar in a built-in 3x5 glyph font.
Game events print to stdout in a canonical format.

The headless front end can also play: `--solve` chains
generated levels from a seed, driving the player along BFS
paths computed from the verifier's own reachability (doors
closed before the key, open after it) with real movement and
collision, logging every event; `--looptest` runs a damage,
heal, death and solve ordeal on a fixture level. Both are test
instruments, and both run in the verification below.

Interactive controls (both native front ends): W/S or Up/Down
walk, A/D strafe, Left/Right arrows or Q/E turn, Space or F
fires, Shift runs, Esc quits.

The headless front end reads a movement script, one command per
line: `snap NAME`, `turn DEG`, `face DEG`, `fwd D`, `back D`,
`left D`, `right D`, `pos X Y`. Distances are in cells, angles
in degrees, 0 faces east, positive turns right. It writes PNG
frames, which is how every screenshot in this repository was
produced and verified without a display.

### Verification highlights

All run December 4, 2026, after the code review fixes (the full
record, including the review's eleven findings, is in
`proto/PROTO.md`):

- Asset integrity: zip SHA-256 matches the project-signed
  checksum. WAD parses: 3,610 lumps, 963 textures.
- Scripted walk: `levels/walk1.txt` drives level 1 from the
  start cell east down the corridor, south, and up to the
  locked door; positions after each command landed exactly as
  scripted. Thirteen frames in `proto/frames/` cover both
  levels, the door close-up, and the sprite shots.
- Determinism: two full headless runs of the walk script
  produce byte-identical PNGs. The AddressSanitizer build and
  the release build also agree byte for byte. (Byte identity is
  guaranteed for repeated runs of the same build; across
  machines it also depends on libm trig agreeing in the last
  bit, which is likely but not promised.)
- Texture selection: the same viewpoint rendered with
  `@wall STARTAN3` and `@wall COMPBLUE` differs completely
  (different SHA-256), and the door texture is unmistakably
  distinct from both wall textures.
- Sanitizers: the full tool suite and all scripts run clean
  under AddressSanitizer and UndefinedBehaviorSanitizer.
- Malformed inputs, all under the sanitizers, no crashes, clean
  exit codes: WADs truncated to 1 KB and to 400 KB, 200 random
  bytes, a WAD header claiming 2,000,000,000 lumps, a directory
  offset past end of file, a corrupted TEXTURE1 (degrades
  gracefully, still renders), empty and junk level files, a
  script with `fwd 1e9` and a teleport outside the grid, and a
  nonsense framebuffer resolution.
- The headline code review find: when a wall slice is taller
  than the screen, texture sampling started at the top of the
  texture instead of the visible band. Close walls showed the
  wrong band. It affected the edge columns of seven of the
  thirteen fixture frames. Fixed, and every frame re-rendered
  and re-verified afterwards.

Phase A (the gameplay loop, later the same day; the full record
is in `proto/PROTO.md`):

- The loop test proves the rules in the engine: one enemy hit,
  a medikit heal, death after ten hits with consecutive hits
  exactly 60 ticks apart (the cooldown made visible), reset,
  and a full solve of the fixture (key, door, exit).
- Solve mode chained 3 generated levels on one seed and 10 on
  another, every level completed through the real movement and
  collision code, with event logs byte-identical across
  repeated runs and frames byte-identical too.
- The generator core was extracted into `gen/genlib.c` so the
  game can call it; the rebuilt batch tool regenerates the
  shipped 24-level batch byte for byte, and the standalone
  verifier still agrees 200 of 200 on the stress batch.
- The thirteen fixture frames are byte-identical before and
  after the Phase A changes (the scripted front end does not
  run the game loop, so its doors stay shut).
- Sanitizers clean across the loop test, solve mode, both SDL
  modes, and the malformed battery, after a review whose main
  find was a WAD leak (about 28 MB) on level-load failure
  paths, since fixed; the publish verification caught one
  more of the same class on the solve mode's frame-write
  failure path, also fixed and added to the battery.

Phase C (combat, lookahead, and the platform layer, later the
same day; the full record is in `proto/PROTO.md`):

- A dedicated combat test (`--combattest`, two purpose-built
  fixtures) proves the combat numbers in the engine: enemy
  steps at exactly ticks 30, 60 and 90; three shots at ticks
  60, 75 and 90 kill (enemy health 20, 10, 0, ENEMY_DOWN at
  90); a wall shot spends ammo and hits nothing; the ammo box
  takes the pool 46 to 66; burning the pool dry takes exactly
  66 shots and one more pull dry-fires; a sealed enemy with
  no line of sight never moves. Armor: +50 on pickup, then
  contact hits at exactly 60-tick spacing read health/armor
  95/45 and 90/40 (each 10-point hit split 5 absorbed, 5
  through).
- The Phase A battery passes unmodified (loop test all three
  segments; solve chains of 3 and 10 levels). Hunting enemies
  now deal damage on those runs: the 10-level chain dies twice
  and replans, completing all 10. Lookahead changed no solve
  log by a single byte.
- Backward compatibility: the standalone verifier's verdicts
  on the five fixtures are unchanged, the pre-Phase-C batch
  still verifies 24 of 24, and the new batch (24 of 24, plus a
  200-level stress batch at 200 of 200, all external PASS)
  differs from the old only by `A`/`R` dressings: stripped
  back to `.`, it reproduces the old batch byte for byte.
- The SDL2 front end was removed and replaced by the native
  platform layer. The Windows exe is cross-built on the bench
  (win32-thread-model MinGW, libgcc static) and its import
  table machine-checked: only KERNEL32, USER32, GDI32 and
  msvcrt, 88 symbols, every one resolving against the system
  DLLs' export tables, 0 missing. The X11 front end runs its
  scripted test mode under Xvfb. Wine could not initialize a
  prefix in the bench sandbox (wineboot aborts before any
  guest program runs), so the exe's first live run is on the
  reader's Windows machine, from the `play/` folder.
- Sanitizers clean across the combat test, loop test, solves,
  demo, frames, the X11 test mode and the malformed battery.
  The battery's wild script caught one real issue (a renderer
  DDA overflow on out-of-range scripted camera positions),
  fixed by clamping the renderer's working camera; every
  fixture frame re-renders byte-identical after the fix.

## 8. The Glimmer connection

The model side of the project runs on NanoTensorStreamEngine-o2
(NTSE-o2), a separate repository:

https://github.com/wetwaferworks/NanoTensorStreamEngine-o2

Nothing in this repo replaces or vendors that engine; the probe
driver calls it as an external binary. NTSE packs language
models into `.nq2` files at 4, 6, and 8 bits per weight and runs
them with a pure C forward engine. The model under test is Muse
Glimmer 30B, packed at 4 bits (the U4 pack), run by the
`nq2_glimmer_infer` forward engine in raw completion mode (no
chat template; the encoder prepends BOS), greedy decoding, 4
threads, generation cap 90 tokens (about 1.7 times the denser
reference level's 52 tokens: enough for a full grid plus slack,
small enough to bound the run).

### The zero-shot probe, and its honest results

Two prompts (`prompt1.txt`, `prompt2.txt`), differing in wording
and in which reference level they show, so greedy decoding
produces two distinct shots. Both state the legend and the
contract (key reachable without crossing a door; exit reachable
through the door after the key) and end by asking for a new
level.

Bench physics, measured: one weight sweep streams the 14 GB
pack from disk (the bench has about 8 GB of RAM, so the pack
cannot stay cached). Prefill of prompt 1 (152 positions) took
about 1,500 seconds, roughly 9.9 seconds per position. Decode
costs about 208 seconds per token. A single sample is therefore
a run of roughly 3 to 6 hours. Slowness here is a property of
the bench, not of the model or the format.

Final results (collection addendum, December 4, 2026):

- **Sample 1 completed** (driver exit 0; prefill 1521.7 s). The
  generated text, verbatim, was: a space, then `##########`,
  then `#S..#....#`, then `#..#.#..E#`, then `#..`, at which
  point the run hit the token cap ("[sequence full]").
  Classification: MODEL output, INCOMPLETE. The fragment is
  format-correct: a full wall border row, `S` at the top-left
  interior, interior wall segments, an `E` placed. It matches
  neither fixture verbatim (fixture row 2 in the two reference
  levels is `#S...#...#` and `#S.......#`; her rows do not
  appear in `prompt1.txt`), so it is not a copy of the example.
  Zero-shot, the model began producing the format. At 3.5 of 10
  rows it is not verifier-runnable, and no stronger claim is
  made for it.
- **Sample 2 produced no generation.** It started, its prompt
  loaded (131 tokens), and it left no completion record; the
  process is gone. Classification: INFRA, no result. It says
  nothing about the model, and it is recorded so that it never
  gets counted as one.
- An earlier piece of evidence, reported at its true weight:
  the next-token distribution immediately after prompt 1 was
  diffuse (top candidate `" \n"` at 13 percent, no grid
  fragment in the top 5), at exactly the point where a
  format-locked model would commit to a wall row. One token is
  weak evidence. The completed sample's fragment cuts the other
  way: once generating, the format was right. Both are in the
  memo; neither is inflated.
- U8 was not probed: at roughly twice the U4 pack size its
  sweep cost doubles, and the time budget did not honestly
  allow it. Recorded as a gap.

The bottom line of the exploration: nothing in this round
contradicts the plan, and the evidence points the way the prior
said it would. Prompting alone does not reliably lock the
format in; the contract will very likely have to be trained.
The training target is unusually well defined, because the
verifier turns "a good level" into a decidable property, and
the generator in section 5 can manufacture unlimited verified
training levels, with structure (key before door, exit behind
door) a property of every example. Whether fine-tuning teaches
the solvability constraint itself or only the surface format is
an open question, and the verifier makes it measurable: pass
rate on held-out prompts, before and after.

## 9. Determinism guarantees

Determinism is a design rule across the whole project, not a
property of one part:

- **The verifier** is a pure function of the level file. Same
  bytes, same verdict, forever.
- **The generator** uses splitmix64 in pure uint64 arithmetic:
  no floating point, no `rand()`, no time seeds, no environment
  input. Per-level streams derive only from (master seed,
  index), so one level's fate can never shift another's. Same
  seed and flags produce byte-identical files on any platform,
  proven by generating the deliverable batch twice and
  comparing SHA-256 lists (24 of 24 identical).
- **The character raycaster** is a pure function of level plus
  angle: all four shipped frames are byte-identical across
  repeated runs, hashes recorded in `raycast/RAYCAST.md`.
- **The textured prototype's headless front end** produces
  byte-identical PNGs across repeated runs of the same build,
  and its sanitizer and release builds agree byte for byte.
  Across machines, byte identity also depends on libm trig
  agreeing in the last bit, which is likely but not promised;
  that caveat is stated wherever the claim is made.
- **The model probe** used greedy decoding precisely so that a
  completed sample is reproducible in principle; the bench's
  speed, not the decoding, is what made samples scarce.

## 10. Known limits, stated plainly

- **The model does not generate finished levels yet.** The one
  completed zero-shot sample is a format-correct fragment cut
  off by the token cap. Model generation as a capability is a
  training goal, not a present fact. Everything playable in
  this repository today comes from the procedural generator or
  the hand-made fixtures.
- **Doors open, instantly and permanently.** There is no
  opening animation, no closing, and the key is not consumed:
  one key opens every door in a level, matching the verifier's
  semantics. The raised-leaf render is a static band.
- **Enemies have one frame, one behavior, and no ranged
  attacks.** One front frame (`A1`), no rotations, no walk
  animation (a step is a hop), no pain or death animation. The
  single behavior is the Phase C hunt: sight, BFS approach,
  contact damage on a fixed cooldown, with armor absorbing
  half. The player's single weapon is the pistol: no weapon
  view sprite, no muzzle flash, no second weapon yet. The
  pickup sprites share the single-frame treatment.
- **The exit cell has no 3D marker yet.** `X` is plain floor in
  the render.
- **Floors and ceilings are flat colors** averaged from real
  WAD flats, plus a mild fixed vertical gradient. No floor
  casting.
- **One layout family.** Every generated level is a two-region
  key-and-door hunt across a single spine. That shape is the
  guarantee, and it is also the aesthetic ceiling: no multi-door
  chains, no second key, no alternate routes. Clutter is
  pillars and stubs placed by a connectivity rule, not authored
  rooms or corridors. Enemy and health counts are formulaic,
  never playtested for balance. The generator guarantees
  reachability and structure, not difficulty or pacing.
- **The character raycaster draws no sprites** and uses flat
  glyph bands for walls.
- **Sprite vertical anchoring in the prototype is
  approximate** (sprites stand on the floor line with height
  scaled from picture height relative to a 64-unit wall), and
  texture vertical alignment treats every texture as full wall
  height, so short textures stretch. The shipped defaults use
  128-tall textures, where this is exact.
- **The prototype has no sound, no saving, no menus.** The
  gameplay loop is complete (key, door, pickups, damage,
  death, exit, endless next level), and the presentation
  layer around it is still minimal.
- **The Windows exe has not run on a real Windows machine
  yet.** It is cross-built and import-verified on the bench
  (see section 7), and Wine cannot initialize a prefix in the
  bench sandbox, so no emulated run was possible either. Its
  first live run is the reader's, from the `play/` folder.
  The X11 front end is bench-verified end to end.
- **The probe is slow on the originating bench** (about 208
  seconds per decoded token, pack streaming from disk). That is
  a bench property. On hardware that holds the pack in memory,
  the same probe is a different experience entirely.
- U8 and bf16 zero-shot behavior, sampled (non-greedy)
  decoding, levels larger than 16x16 from the model, and
  multi-door chains are all untested.

## 11. Getting started

You need a C compiler. That is all: the interactive windows
use OS-native APIs (on Linux, the Xlib headers that ship with
the OS). Everything else is in the repository, including the
Freedoom assets. On Windows you can skip building entirely:
the `play/` folder at the repository root holds a ready
`DoomInfinite.exe`; double-click it.

### Clone

```
git clone https://github.com/wetwaferworks/NanoTensorDoomInfinite.git
cd NanoTensorDoomInfinite
```

### Build and self-test the verifier

```
cc -O2 -std=gnu11 -o doom_verify doom_verify.c
./doom_verify level_valid_1.txt            # PASS
./doom_verify level_valid_2.txt            # PASS
./doom_verify level_broken_nokey.txt       # FAIL NO_KEY
./doom_verify level_broken_keybehind.txt   # FAIL KEY_LOCKED_AWAY
./doom_verify level_broken_exitwalled.txt  # FAIL EXIT_UNREACHABLE
```

### Generate a level, and verify it

```
cd gen
cc -O2 -std=gnu11 -o doom_gen doom_gen.c genlib.c
./doom_gen --seed 42 --count 10 --outdir my_levels
cd ..
./doom_verify gen/my_levels/gen_s42_i000_10x10.txt   # PASS
```

(The exact filename depends on the size the stream drew; the
batch report printed by `doom_gen` lists what it wrote. Every
generated level is verified twice by the generator itself, and
running the standalone verifier over it is a third, independent
check.)

### See a level in characters

```
cd raycast
cc -O2 -std=gnu11 -o raycast raycast.c -lm
./raycast ../level_valid_1.txt 0 frame.txt frame.ppm
cat frame.txt
cd ..
```

### Play a level in textures, headless first

```
cd proto
make            # builds wadtool, headless, doom_x11 and doom_win.exe
                # (front ends build when their platform tools are found)
./wadtool assets/freedoom2.wad info
./headless assets/freedoom2.wad levels/level1.txt levels/walk1.txt frames
```

The frames land in `proto/frames/` as PNGs: the start view, the
corridor, the door close-up, and the rest of the scripted walk.

### Play it interactively

Windows, no build at all: double-click `DoomInfinite.exe` in
the `play/` folder at the repository root. It finds
`freedoom2.wad` next to the exe and starts endless mode at
seed 1337.

Linux:

```
make doom_x11
./doom_x11 assets/freedoom2.wad levels/level1.txt
```

Or skip the file and play endless generated levels, chained
and verified in the game itself:

```
./doom_x11 assets/freedoom2.wad --seed 1337
```

Walk with W/S, strafe with A/D, turn with the arrow keys or
Q/E, fire with Space or F, hold Shift to run, Esc to quit. Get
the key, push into the door to open it, mind the enemies (they
hunt now; three pistol hits drop one), watch your health,
ammo and armor on the HUD, and step on the exit for the next
level. Try a generated level by
pointing the same command at any file from `gen/levels/` (the
generator already wrote its palette header), or write your own
level in the encoding from `ENCODING.md`, give it `@wall`,
`@door`, and `@enemy` header lines naming textures and a sprite
from the WAD, verify it, and walk it.

Windows (MinGW), building from source: any MinGW gcc, no
libraries beyond the operating system's (the game module
links the generator library from `..\gen`):

```
gcc -O2 -std=gnu11 -I..\gen -o doom_win.exe src\win32_main.c src\wad.c src\level.c src\engine.c src\game.c src\img.c src\hud.c ..\gen\genlib.c -lgdi32 -luser32 -lm
gcc -O2 -std=gnu11 -I..\gen -o headless.exe src\headless.c src\wad.c src\level.c src\engine.c src\game.c src\img.c src\pngw.c ..\gen\genlib.c -lm
gcc -O2 -std=gnu11 -o wadtool.exe  src\wadtool.c  src\wad.c src\img.c src\pngw.c -lm
```

Then:

```
doom_win.exe assets\freedoom2.wad levels\level1.txt
doom_win.exe assets\freedoom2.wad --seed 1337
```


One Windows note for the generator: its `mkdir` is POSIX, so on
Windows create the output directory beforehand. The generator
otherwise only needs libc.

### Where to read next

- `ENCODING.md` for the format contract in full.
- `gen/GEN.md`, `raycast/RAYCAST.md`, and `proto/PROTO.md` for
  each part's design, verification record, and code review
  findings.
- `Doom-Infinite-Exploration-2026-12-04.md` for the model
  probe: design, bench physics, failure taxonomy, feasibility
  analysis, and the final per-sample verdicts.
- `RUNS.md` for how generation runs are collected and graded.
