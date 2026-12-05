# NanoTensor Doom: Infinite, Playable Textured Prototype

Date: 2026-12-04. Lab: `~/workspace/nanotensor/doom-lab/proto/`.
Built at JD's direction (Dec 4, 2026): take the free Freedoom WAD
assets, and build a prototype we can actually walk around and play.
JD set the basic shape: small grid levels, a DDA raycaster, a WAD
texture library the level selects from by name, and walls, doors and
sprites constructed the classic way. Creative control inside that
shape was delegated to the implementer.

Everything runtime is pure C, and as of Phase C there are no
third-party libraries anywhere in the project: the SDL2 front end
was removed at JD's direction (Dec 4, 2026) and replaced with our
own platform layer on OS-native APIs only (Win32 on Windows, Xlib
on Linux). The headless tools need nothing but libc and libm: even
the PNG encoder is hand rolled (stored-block zlib streams), so the
headless build has zero library dependencies beyond the C runtime.

## What was built

| File | Role |
|------|------|
| `src/wad.c`, `src/wad.h` | WAD reader: directory lookup, PLAYPAL, COLORMAP, Doom picture (patch) decoding, TEXTURE1/PNAMES texture compositing, flat color averaging |
| `src/level.c`, `src/level.h` | Grid level loader (file and in-memory) with the optional `@wall` / `@door` / `@enemy` palette header |
| `src/engine.c`, `src/engine.h` | Scene build, DDA texture-mapped raycaster with COLORMAP distance shading, billboard sprites with per-column depth occlusion, player movement with circle collision |
| `src/game.c`, `src/game.h` | The gameplay loop: fixed-step ticks, key and door logic, pickups, contact damage with per-enemy cooldowns, death and reset, exit handling, and endless level chaining through genlib |
| `src/headless.c` | Test and capture front ends in one: scripted frames, `--solve` (BFS-driven end-to-end play of generated level chains), `--looptest` (damage, heal, death and solve proof on a fixture), `--demo` (solver playthrough capture), `--combattest` (the Phase C combat battery) |
| `src/win32_main.c` | Interactive front end for Windows (the primary play target): Win32 window, DIB blit of the software framebuffer, keyboard polling, performance-counter timing; links only kernel32, user32, gdi32 and the system C runtime |
| `src/x11_main.c` | Interactive front end for Linux: an Xlib window, keymap polling, software-scaled XPutImage blit; links only the OS-shipped libX11 |
| `src/hud.c`, `src/hud.h` | The framebuffer HUD shared by both interactive front ends: health bar and number, ammo, armor, key indicator, level, deaths, in a built-in 3x5 glyph font |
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
the medikit MEDIA0, `A` (ammo, Phase C) as the ammo box AMMOA0 and
`R` (armor, Phase C) as the green armor ARM1A0. `X` (the exit) has
no sprite in this prototype; see known limits.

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
so you slide along walls.

### The gameplay loop (Phase A, Dec 4, 2026)

The game advances in fixed steps of 1/60 s (`game_tick`). No wall
clock and no randomness anywhere in the loop; all timing is in
ticks. The rules:

- **Key and door.** Walking onto the `K` cell picks up the key
  (its sprite is removed). A `D` door blocks movement until the
  player has the key; with the key, moving into the door opens
  it. The opened cell becomes `d`, permanently passable for the
  level. Rendering choice: an opened door is drawn as a **raised
  leaf**, the top quarter of the door texture hanging at the top
  of the doorway when a ray passes through the cell, with open
  passage beneath it (the classic retracted-door look), instead
  of vanishing or staying a full panel.
- **Health.** Starts at 100 and persists across levels. An `H`
  medikit restores 25, up to 100, and is consumed, but only when
  it would actually heal: at full health the player walks past
  and leaves it for later (the classic rule).
- **Enemies.** Still static sprites with no AI, but contact is
  dangerous: centers within 0.5 cells deal 10 damage, with a
  per-enemy cooldown of 60 ticks (one hit per second from the
  same enemy, exactly, verified below).
- **Death.** At 0 health the player dies: the death is counted,
  health is restored to 100, and the current level resets to its
  pristine state (key, door and pickups restored, player back at
  the start).
- **Exit and chaining.** Stepping onto `X` completes the level.
  In seed mode the game generates the next level from the next
  generator index (genlib, the same stream discipline as the
  batch tool), re-verifies the parsed grid with the strict
  verifier before play, and goes on forever; a candidate that
  somehow failed verification would be skipped and logged, never
  played. Health persists; the key does not. In single-level
  mode the exit resets the same level fresh.

Interactive controls (both native front ends): W/S or Up/Down
walk, A/D strafe, Left/Right arrows or Q/E turn, Space or F
fires the pistol (Phase C), Shift runs, Esc quits. The Windows
front end adds mouse look: click the window to capture the
mouse (the cursor hides and is confined to the window), moving
the mouse turns the player at 0.0025 radians per raw input
count, and holding the left button fires; Esc quits and
releases the capture, and clicking back in recaptures. The
keyboard turn keys work alongside the mouse. The window is
the 640x400 framebuffer scaled to 1280x800. The HUD is drawn into
the framebuffer with a tiny built-in 3x5 glyph font (source data,
no font assets): a health bar and number, ammo and armor
readouts (Phase C), a key indicator (gold when held), the level
number, and the death count. Game events (level start, key,
door, heal, damage, death, completion, and the combat events)
print to stdout in the same canonical format the headless front
end logs.

Two ways to play interactively (Linux names shown; the Windows
build is `doom_win.exe`, same arguments):

```
./doom_x11 assets/freedoom2.wad levels/level1.txt   # one level, repeating
./doom_x11 assets/freedoom2.wad --seed 1337         # endless generated levels
```

On Windows there is a third way: the shipped `play/` folder at
the repository root. Double-clicking `DoomInfinite.exe` there
finds the WAD next to the exe and starts endless mode at seed
1337 with no arguments at all.

### Proving the loop without a display

The headless front end gained two modes that drive the real
engine (real movement, real collision, real game ticks):

```
./headless --solve assets/freedoom2.wad 1337 3 /tmp/solveframes
./headless --looptest assets/freedoom2.wad levels/level1.txt
```

`--solve` chains generated levels from a seed. Per level, a BFS
over the verifier's own reachability (doors closed before the
key, open after it) finds a cell path S to K to X, and the
player is driven along it; every game event is logged. `--looptest`
runs a scripted ordeal on a fixture level: take exactly one enemy
hit, retreat to a medikit and heal, return and stand in contact
until death (checking the hits land exactly 60 ticks apart),
then solve the reset level end to end.

### Demo capture

```
./headless --demo assets/freedoom2.wad 1337 /tmp/demoframes
```

`--demo` films the solver playing. It solves level 1 of the
seed's chain end to end while writing a frame every 3 ticks
(20 fps at the game's 60 ticks per second) as sequentially
numbered PNGs, adds a short hold on each level's spawn view,
then samples the opening of level 2 (a tick budget, default
360). Events log in the same canonical format as `--solve`, so
a demo run diffs clean against a plain solve of the same seed.
The published demo (repo `docs/demo/`, GIF at the top of the
README) is seed 1337: 254 frames, 12.7 seconds, both levels
completed inside the capture (level 2 finished in 280 of its
360 budget ticks), event log identical to the plain solve.
Frames render at the engine's native 640 by 400 and are
upscaled to 640 by 480 with nearest neighbor during assembly
(ffmpeg palette GIF and H.264 MP4).

## Build and run

### Linux, headless tools (no dependencies)

```
make            # builds wadtool, headless, doom_x11 (when Xlib headers
                # are present) and doom_win.exe (when a MinGW cross
                # compiler is found)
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

Nothing to install beyond a C compiler and the Xlib headers
that ship with the OS (on Debian/Ubuntu the `libx11-dev`
package, usually already present with any desktop toolchain):

```
make doom_x11
./doom_x11 assets/freedoom2.wad levels/level1.txt
```

### Windows (JD's PC), MinGW

The easy path is the shipped exe: see "What JD needs to do"
below. To build from source, any MinGW gcc does it (the game
module links the generator library from `..\gen`); the Win32
front end links only operating system libraries:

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

No DLLs to copy next to the exe: it imports only KERNEL32,
USER32, GDI32 and the system C runtime (msvcrt), all part of
Windows itself.

### What JD needs to do on his PC to walk around in it

1. Take the `play/` folder from the repository root (or the
   `DoomInfinite-play.zip`): it holds `DoomInfinite.exe`,
   `freedoom2.wad`, and the Freedoom license.
2. Double-click `DoomInfinite.exe`. The game finds the WAD
   next to the exe and starts endless mode at seed 1337.
3. Walk with W/S, strafe with A/D, turn with the arrow keys
   or Q/E, fire with Space or F, run with Shift, quit with
   Esc. Or click the game window to capture the mouse and
   turn with it, firing with the left button. The console
   window behind the game shows the event log.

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

## Phase A verification (Dec 4, 2026, after the Phase A review fixes)

The gameplay loop build was verified end to end, in the engine,
not on paper:

- **Generator regression**: the genlib extraction is mechanical.
  The rebuilt batch tool regenerates the shipped seed 1337 batch
  byte-identically (all 24 files), the 200-level seed 777 stress
  batch runs with zero discards, and the standalone
  `doom_verify` agrees 200 of 200 on it.
- **Fixture frames unchanged**: all thirteen scripted frames
  re-rendered after the level loader refactor and the engine
  changes; every SHA-256 matches the values recorded in this
  document. The scripted front end does not run the game loop,
  so doors stay shut there, exactly as before.
- **Loop test** (`--looptest` on level 1): one enemy hit
  (health 90), medikit heal (back to 100), then standing in
  contact: 10 hits, death, level reset, player back at start.
  Consecutive hits while standing landed **exactly 60 ticks
  apart**, the cooldown arithmetic made visible. The reset
  level then solved end to end: KEY, DOOR_OPEN at cell (5,3),
  LEVEL_COMPLETE. Result: PASS.
- **Solve mode**: seed 1337 chained 3 generated levels (KEY,
  DOOR_OPEN, LEVEL_COMPLETE on each; the palettes and door
  cells match the shipped batch files for the same seed and
  indices). Seed 424242 chained 10 levels with no deaths and
  no generator skips. Two identical runs produce identical
  event logs (byte for byte) and byte-identical frames.
- **Open door rendering**: a door opened in the real game and
  viewed from 1.2 cells back shows the raised leaf, the top
  quarter of BIGDOOR2 hanging at the top of the doorway, with
  the exit region visible beneath it. Visually confirmed.
- **HUD**: rendered with health 37, key held, level 12, deaths
  2: the bar shows the yellow band (correct for 26 to 50
  health), the key box is filled gold, all glyphs legible.
- **SDL2 front end**: rebuilt against the same bench shim and
  real runtime: `--test 120` passes in both fixed-level mode
  (the scripted wander picks up the key on its own) and seed
  mode (level 1 of seed 1337 generates and plays). Still not
  compiled against the official SDK headers on this bench; the
  first canonical SDK build is on the reader's machine.
- **Sanitizers**: everything above, plus the malformed-input
  battery (truncated and random WADs, a 2,000,000,000-lump
  header, empty, header-only and junk levels, a wild movement
  script, a bad seed, a loop test against a level with no
  enemy, a solve run pointed at an unwritable output
  directory), runs clean under AddressSanitizer and
  UndefinedBehaviorSanitizer, including the SDL front end in
  both modes. The ASan-built generator's batch is identical to
  the release batch.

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

Consciously left as known limits: see the next sections.

## Phase A code review (Dec 4, 2026, same standing order)

The new and touched code (game.c, the level loader refactor,
the renderer's opened-door pass, the headless solve and loop
test modes, the SDL game integration, the genlib extraction)
was re-read end to end as a reviewer: door state transitions,
pickup consumption, damage cooldown arithmetic, generator
integration memory handling across level loads, leak behavior
per level transition, and HUD bounds. Findings, all fixed and
re-verified (the whole Phase A verification above was re-run
afterwards, and the fixture frames and solve logs are unchanged
by the fixes):

1. **WAD leaked on level-load failure paths (memory).** The
   scripted front end loaded the WAD, then returned early when
   the level failed to load, never freeing the WAD (about
   28 MB with its tables). The same shape existed on the
   scene-build, framebuffer and script-open failure paths, and
   in the loop test's setup failures. LeakSanitizer caught all
   three malformed-level cases. Every early return in the new
   and touched front ends now frees what it holds; the battery
   re-runs clean.
2. **Medikits were consumed at full health (rules).** Walking
   over a medikit at 100 health ate it for a heal of zero. The
   classic rule now applies: a medikit is consumed only when it
   would actually heal. The loop test's heal (at 90) is
   unaffected; a full-health solve no longer logs phantom
   heals.
3. **Level reset could leave a dangling grid (robustness).**
   If a death reset ever failed mid-clone (allocation failure
   only), the working level could be left with dimensions but
   no cells, and the renderer's cell lookup would dereference
   null. `level_at` now treats a missing grid as solid wall,
   and the chain-failure path in level completion resets the
   level instead of re-firing the exit every tick.
4. **A comment claimed the parse lines were unmodified.**
   The shared level parser strips trailing newlines in place;
   the comment now says so, and both loaders own their line
   copies for exactly that reason.
5. **The solve mode's frame-write failure path leaked
   everything (memory).** Found during the publish
   verification, after the review pass above: `--solve` with
   an unwritable output directory returned without freeing
   the framebuffer, the scene, the game, or the WAD (29.7 MB
   under LeakSanitizer). The solve-failure path directly
   below it already freed correctly; the frame-write path
   now frees the same way, the case is in the battery above,
   and the solve logs are unchanged by the fix.

Checked and found sound, no change: the door hook opens only
doors that actually block the attempted axis move (at most the
four cells a player box can overlap; the retry guard is 8);
cooldowns decrement once per tick before interactions, which
is what makes the 60-tick spacing exact; level transitions
free both level copies and rebuild from the pristine clone,
with the scene rebuilt by the front end from the new level's
palette (verified across 10-level chains under ASan, no growth
in allocations); the generator integration verifies the parsed
grid a second time, strict, before a chained level is played;
HUD drawing is clamped to the framebuffer on every rectangle.

## Phase C: combat, lookahead, and the platform layer (Dec 4, 2026)

Phase C is Gizmo's P1 lane cut to Elfie's skeleton (one weapon,
one enemy behavior, ammo and armor), plus two additions from the
same evening: Gizmo's P6 generation lookahead, in its lite form,
and JD's platform directive: no third-party libraries anywhere,
our own OS-native front ends, and a Windows exe JD can simply
double-click.

### Combat rules (all numbers fixed, all in ticks or cells)

- **The pistol.** `game_fire()` resolves one hitscan shot
  instantly along the player's facing. Ammo starts at 50 (cap
  200); each shot costs 1; firing at 0 does nothing but report
  a dry fire (EV_DRYFIRE). The cooldown between shots is 15
  ticks; a fire call during the cooldown is ignored entirely,
  and a dry fire also starts the cooldown, so a held trigger
  clicks at the firing rate. Damage is 10 per hit.
- **Shot resolution.** A dedicated DDA in game.c walks the grid
  from the player along the facing and returns the distance to
  the first solid cell; it is the same traversal the renderer
  performs, so the wall a shot stops at is the wall the player
  sees at the center column. Enemies are tested analytically
  against the ray: an enemy whose center projects onto the ray
  within 0.5 cells, in front of the player and nearer than the
  wall, is a candidate; the nearest candidate takes the hit.
  The rule is center based, like the touch rule, and is the
  documented approximation: the renderer occludes sprites per
  column, the shot judges by the center ray only.
- **Pickups.** Two new dressing cells join the encoding: `A`
  (ammo box, AMMOA0 sprite) restores 20 ammo and `R` (armor,
  ARM1A0 sprite) restores 50 armor up to 100. Both follow the
  medikit's classic rule: consumed only when they would
  actually add. The generator sprinkles them (GEN.md) and every
  verifier treats them as open floor (ENCODING.md).
- **Armor.** Contact damage is 10. Armor absorbs half of it,
  rounding down (exactly 5 of 10), limited by the armor left,
  and depletes by what it absorbed: with 3 armor left a hit
  absorbs 3 and health loses 7. Armor is lost on death; ammo
  is kept.
- **Enemies hunt.** An enemy has 30 health (three pistol
  hits). Its step clock runs from the level's start: at ticks
  30, 60, 90, ... it attempts one step. A step happens only
  with line of sight to the player: the centers are at most 8
  cells apart and a grid DDA between them crosses no solid
  cell. The step follows a BFS path over non-solid cells;
  neighbors are explored in the fixed order east, west, south,
  north, so equal-length routes resolve by that order, never
  by chance. With no sight or no path the enemy holds. Contact
  damage is unchanged from Phase A (10 per hit, per-enemy
  60-tick cooldown, armor absorption applied). A shot enemy at
  0 health dies: its sprite is removed, it deals no more
  contact damage, and EV_ENEMY_DOWN is logged. Enemies may
  share cells with each other and with pickups; only walls and
  closed doors block their paths.
- **Events.** SHOT (ammo after), DRYFIRE, ENEMY_HIT (enemy
  index, its health after), ENEMY_DOWN, AMMO_PICKUP (ammo
  after), ARMOR_PICKUP (armor after) join the log; DAMAGE now
  also reports the armor after the hit.

### Generation lookahead (P6, lite)

In chain mode the next level is produced and verified the
moment the current one starts, not when the exit is stepped
on: `chain_load_next` installs the lookahead slot's level and
immediately refills the slot. Production is synchronous and
single threaded; the generator is fast and deterministic, so
the exit transition never waits. The level sequence, the
generator indices and the skip set are exactly what on-demand
production produced (only EV_GEN_SKIP timing moves: a skip is
now logged when the lookahead is produced, during the previous
level). If a refill ever exhausted its tries, the slot simply
stays empty and the next transition produces on the spot, as
before.

### The platform layer (SDL removed)

`src/sdl_main.c` is deleted. In its place:

- `src/win32_main.c`: a Win32 window (RegisterClass /
  CreateWindow), the framebuffer converted per frame into a
  32-bit top-down DIB and blitted with StretchDIBits, keyboard
  state polled with GetAsyncKeyState, timing from
  QueryPerformanceCounter, and the same fixed-step accumulator
  and scripted `--test N` mode as before. It is a console
  program, so the canonical event log prints in the console
  window behind the game. With no arguments it resolves its
  assets relative to the exe (freedoom2.wad beside it, else
  assets/freedoom2.wad) and starts endless mode at seed 1337:
  the double-click path. It also reads the mouse through the
  raw input API for mouse look (see the playtest fix section
  below).
- `src/x11_main.c`: the same front end on the OS-shipped
  Xlib only: XCreateSimpleWindow, keymap polling via
  XQueryKeymap, the framebuffer upscaled 2x in software into
  an XImage and put with XPutImage, CLOCK_MONOTONIC timing.
- `src/hud.c`: the HUD moved out of the old front end and is
  shared by both: two rows in a 26 px bar (health bar, HP,
  AMMO, ARM, KEY on row 1; LV and DEATHS on row 2), with the
  M, O and R glyphs added to the 3x5 table.

The Makefile builds `doom_win.exe` with a MinGW cross compiler
when one is found (PATH, then the bench toolroot), linking
libgcc statically, and `doom_x11` when the Xlib headers are
present. There is no SDL detection left anywhere.

## Phase C verification (Dec 4, 2026, after the review fixes)

- **Combat test** (`--combattest` on two purpose-built
  fixtures in `levels/`): segment 1 (combat1.txt) proves the
  approach and the shooting. The enemy steps at exactly ticks
  30, 60 and 90 (one cell each, positions asserted), and three
  shots fired at ticks 60, 75 and 90 produce ENEMY_HIT with
  enemy health 20, 10, 0 and ENEMY_DOWN at tick 90. A shot
  into a wall spends ammo and hits nothing. The ammo box
  takes the pool 46 to 66 (the +20 pickup rule). Burning the
  pool dry takes exactly 66 more shots; one further trigger
  pull produces exactly one DRYFIRE and the pool stays 0.
  Total SHOT events: 70 (3 kill, 1 wall, 66 burn). A second
  enemy sealed behind a wall row (no line of sight, no path)
  never moves, and the segment takes zero damage. Segment 2
  (combat2.txt) proves armor: the pickup grants exactly 50
  with no damage taken; the enemy then crosses the room on
  its own, steps onto the player, and its first two hits land
  exactly 60 ticks apart with health and armor reading 95/45
  then 90/40: each 10-point hit split 5 absorbed, 5 through.
  Result: PASS, both segments.
- **Phase A battery, unchanged**: `--looptest` passes all
  three segments (the enemy now walks to the player in
  segment B; the test's own assertions, one hit at 90, hits
  exactly 60 ticks apart, death and reset, fixture solved,
  are unmodified and hold). `--solve` chains seed 1337 for 3
  levels and seed 424242 for 10, exit 0. Enemies hunt now, so
  the solver takes hits it never used to: seed 1337 finishes
  at health 70, and seed 424242 dies twice and replans,
  completing all 10 levels (Phase A had no deaths). The solve
  summaries now also report final ammo and armor.
- **Lookahead is behavior-preserving**: the solve logs for
  both seeds are byte-identical to the pre-lookahead Phase C
  logs. The level sequence did not move; only production
  timing did.
- **Determinism**: two identical combat test runs produce
  byte-identical logs; two demo runs produce byte-identical
  logs and all 256 frames byte-identical.
- **Backward compatibility**: the standalone verifier gives
  the five root fixtures their Phase A verdicts unchanged
  (PASS, PASS, FAIL NO_KEY, FAIL KEY_LOCKED_AWAY, FAIL
  EXIT_UNREACHABLE), and the pre-Phase-C generator batch still
  verifies 24 of 24. The new batch differs from it only by
  `A`/`R` dressings: stripping them back to `.` reproduces the
  old batch byte for byte, all 24 files. Fresh batches from
  the new generator: seed 1337, 24 of 24 with 0 discards and
  24 of 24 external PASS; seed 777 stress, 200 of 200 with
  0 discards and 200 of 200 external PASS. GEN.md has the
  hashes.
- **Fixture frames unchanged**: the eleven comparable scripted
  frames re-render byte-identical to the shipped `frames/`
  (level 1 and 2 contain no `A`/`R` cells, and the renderer
  changes are additive). The six generator frames also
  re-render byte-identical (no `A`/`R` cell falls in those
  views).
- **The Windows exe**: built on this bench with the
  win32-thread-model MinGW from the bench toolroot
  (gcc 13-win32), libgcc linked statically. Import table
  machine-checked: the exe imports only KERNEL32.dll (18
  symbols), USER32.dll (15), GDI32.dll (1: StretchDIBits) and
  msvcrt.dll (54), 88 symbols in total, and every one resolves
  against the export table of the corresponding system DLL
  (checked against Wine's copies): 0 missing. No runtime DLL
  is bundled, so there is nothing to mismatch the compiler's
  thread model. The exe ships in the repository's `play/`
  folder with the WAD, the license and a how-to.
- **The X11 front end**: compiled clean on this bench and
  smoke-tested under Xvfb: `--test 120` in fixed-level mode
  and `--test 60` in seed mode both run the real loop (the
  scripted wanderer takes a hunting enemy's contact hit and
  picks up the key) and print `x11 test ok`.
- **Wine smoke test, blocked by the bench, not the exe**:
  Wine is installed (system 9.0 and the toolroot build), but
  in this sandbox neither build can initialize a prefix:
  wineboot aborts with `free(): invalid pointer` before any
  guest program runs, on four attempts with and without a
  display. The exe therefore could not be run under Wine
  here. Its code is the same source that runs natively in the
  X11 build and the headless tests, and its imports are fully
  verified above; the first actual Windows run is JD's, from
  the `play/` folder.
- **Sanitizers**: the combat test, loop test, both solves,
  the demo, the scripted frames and the X11 front end in test
  mode all run clean under AddressSanitizer and
  UndefinedBehaviorSanitizer, as does the malformed battery
  (truncated and random WADs, a 2,000,000,000-lump header,
  empty, header-only and junk levels, a wild movement script,
  a bad seed, a loop test against a level with no enemy, a
  solve pointed at an unwritable directory). One case in that
  battery found a real issue; see the review below. The
  ASan-built generator's batch is byte-identical to the
  release batch.

## Phase C code review (Dec 4, 2026, same standing order)

The combat code (game.c's fire, sight, step and armor paths,
the level and verifier symbol tables, the generator sprinkle,
the lookahead, the two new front ends) was re-read as a
reviewer: shot-ray versus sprite occlusion consistency, BFS
bounds at grid edges, armor rounding, ammo underflow, enemy
removal during iteration, and generator/verifier agreement on
the new cells.

Found and fixed:

1. **The renderer's DDA could overflow on an out-of-range
   camera (robustness, found by the sanitizer battery).** The
   scripted front end takes `pos X Y` verbatim; a wild script
   placing the camera at -1e308 made `(int)pl->x` saturate and
   the DDA's cell step overflow a signed int (UBSan: `-1 +
   -2147483648`). This is renderer code from the first round,
   reachable only through scripted camera positions no game
   produces; Phase C's harsher wild script exposed it.
   `scene_render` now works on a clamped copy of the camera
   (positions beyond 512 cells, or a non-finite angle, are
   pulled into range). Every real render is bit-for-bit
   unaffected, proven by the fixture frames above re-rendering
   byte-identical after the fix, and the wild script now runs
   clean.

Checked and found sound, no change: the shot DDA and the
renderer's traversal compute the same boundary distances, so
a shot stops at the wall the center column shows; the enemy
BFS and the sight DDA both treat out-of-bounds as solid and
cap their walks; armor absorption is `damage / 2` in integer
arithmetic, clamped by the armor remaining, and the EV_DAMAGE
report carries both post-hit values; ammo is decremented only
after the zero check, and pickups clamp at the cap, so the
pool cannot underflow or overflow; a killed enemy is flagged
taken, never removed from the array, so no iteration in the
tick, the step pass or the shot pass can be disturbed by a
death mid-loop; the lookahead slot is freed on consume, on
replace and in game_free (the solve runs above are
LeakSanitizer clean); the generator's `A`/`R` draws come
after every earlier draw of the attempt, which is why the
geometry proof above holds; and all four symbol tables (level
loader, standalone verifier, generator's verifier, batch
tool's post-write check) agree that `A` and `R` are floor.

## Playtest fix: mouse look (Dec 4, 2026, evening)

JD's first hands-on report from the shipped exe: he could walk
and play, but there was no mouse capture and no mouse look.
Both were missing because the Win32 front end was keyboard
only. Fixed the same evening, in `src/win32_main.c` only; no
game logic changed.

- **Raw input.** The window registers for raw mouse input
  (RegisterRawInputDevices, RIDEV_INPUTSINK) and reads the
  relative counts out of WM_INPUT, so turning is free of
  pointer acceleration and ballistics. Absolute-mode reports
  (remote desktop, virtualized pointers) are ignored.
- **Sensitivity.** 0.0025 radians per raw count (about 115
  degrees for an 800-count sweep). The counts accumulated
  since the last frame are folded into the player's angle
  once per frame, in the front end only; the fixed 1/60 s
  game loop and the game core never see the mouse.
- **Capture.** Clicking the window captures the mouse: the
  cursor hides and is confined to the client area (re-clipped
  every frame, so moving or resizing the window stays
  correct). The capturing click itself does not fire. While
  captured, holding the left button fires the pistol through
  the same game_fire path and cooldown as Space/F. Esc quits
  and releases the capture; if capture is taken away (alt-tab,
  WM_CAPTURECHANGED) the cursor and clip are restored, and
  clicking back in recaptures. Keyboard turning (arrows, Q/E)
  keeps working alongside the mouse.
- **Scope.** The X11 front end stays keyboard only for now;
  Windows is the play target and the gap JD reported.

Verification (Dec 4, 2026, evening): rebuilt with the bench
MinGW (win32 thread model flavor, libgcc static); the import
table still shows only KERNEL32, USER32, GDI32 and msvcrt.
The headless battery is unchanged, as it must be with game
logic untouched: solve of seed 1337 over 3 levels ends with
the identical summary (levels_solved=3, deaths=0, final
health 70, final ammo 70), looptest PASS, combattest PASS.
Under Wine on a virtual display the exe opened its window,
registered raw input without complaint, ran the scripted
`--test 120` mode through the real loop (an enemy landed a
hit on schedule) and printed "win test ok", exit 0.

## Playtest fix 2: the visible weapon (Dec 4, 2026, evening)

JD's second report from the same session: the weapon did not
appear to be usable. The diagnosis, verified in the source:
game_fire was never broken (hitscan resolution, ammo and the
cooldown all correct, and the combat battery proved the
three-shot kill). But the renderer drew no weapon view
sprite, no muzzle flash and no hit feedback anywhere, a gap
this document's own honest limits had recorded, so from the
player's seat firing was completely invisible and read as
broken. Fixed the same evening, in the draw path only.

- **Weapon viewmodel.** scene_build now also decodes the
  Freedoom pistol view sprites: PISGA0 (idle, 82x92) and
  PISGE0 (the firing flash frame, 86x120). A new draw step,
  scene_draw_weapon, runs after scene_render in every front
  end (Win32, X11, headless) and blits the sprite unshaded at
  the bottom center, scaled by framebuffer height over 200
  (the pictures are authored for the classic 200-line view),
  so the pistol occupies the classic share of the screen.
- **Muzzle flash.** The flash frame shows for 3 ticks after a
  successful shot. A dry fire shows no flash. The timing rides
  on a presentation-only counter, shot_flash: set where
  EV_SHOT fires, decayed per tick, read only by front ends.
- **Hit feedback.** A hit enemy renders flash-tinted for 6
  ticks: its distance-shaded color blended half way to white,
  a brightening in every channel by construction. (The first
  attempt, shading through COLORMAP level 0, was measured and
  rejected: Doom colormaps remap palette indices rather than
  scaling them, and 275 channel values in the test frame went
  darker, not brighter.) The timer is a second
  presentation-only counter, hit_flash on the entity, set
  where EV_ENEMY_HIT fires.
- **Crosshair.** scene_draw_weapon also draws a small plus at
  the exact center of the view (light pixels with a dark
  shadow pass), because the shot resolves along that ray.
- **What did not change.** No rule, event or outcome: the two
  counters are written at the same moments the matching
  events fire and nothing in the game reads them back.

Verification (Dec 4, 2026, evening): the full event logs of
the solve (seed 1337 over 3 levels, and seed 424242 over 10),
the looptest and the combattest are byte-identical to
captures taken before the change; that identity, not the
frame hashes, is the determinism proof for this fix. A
throwaway harness (not shipped) fired the combat fixture's
pistol from the start cell: health 30 to 20, hit_flash 6,
shot_flash 3, ammo 49, and the rendered enemy differed from
the unhit frame in 2,107 pixels inside the enemy's screen
box, every one a brightening, zero darker; after 7 still
ticks both counters reached 0 and the frame was byte
identical to the pre-shot frame again. All 13 fixture frames
were re-baselined (new hashes in the frame inventory above):
they now carry the overlay, and repeated runs still agree
byte for byte. The published demo was recaptured with the
new renderer (254 frames, event log identical to the plain
solve) and reassembled at the same format (GIF 9,710,403
bytes, MP4 2,516,800 bytes).

## Honest limits

- **Doors open instantly and stay open.** No opening
  animation timing, no closing, and the key is not consumed:
  one key opens every door in the level, matching the
  verifier's semantics. The raised-leaf render is a static
  band, not an animated leaf.
- **One enemy frame, one weapon, one behavior.** Enemies
  render as the `A1` front frame only: no rotations, no
  animation; when one steps to a new cell its sprite hops,
  there is no walk cycle. Their single behavior is the Phase C
  hunt (sight, BFS approach, contact). They have no ranged
  attacks, no pain state and no death animation: a killed
  enemy simply vanishes. The player's single weapon is the
  pistol; it has a view sprite and a muzzle flash frame since
  the evening playtest fix below, but no recoil animation
  beyond that frame and no firing sound. The pickup sprites
  share the single-frame treatment.
- **The solve driver is a test tool, not a playing AI.** It
  follows BFS paths on the grid with full knowledge of the
  level. It proves the loop fires; it does not play well, and
  it is not evidence about difficulty or fun.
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
- **No sound, no saving, no menus.** The deliverable is the
  pipeline from selected art to a playable, endless game: the
  loop is complete (key, door, pickups, damage, death, exit,
  next level), and the presentation layer is still minimal.
- Performance: a 640x400 frame renders in well under a tenth of a
  second on this shared bench CPU, single threaded, so the
  native front ends are comfortably real time at this
  resolution. Enemy pathing is a small BFS per enemy per 30
  ticks; nothing in the combat layer changes the frame budget.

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
f01 69214934889d1ca4, f01_compblue e4b0ecbcb9af37a1,
f02 b4c0668941b677fd, f03 4ec700eb8947bb55, f04 cdae325702c2c57e,
f05 9616d66109cbec0f, f06 f73e1055d65675e3, f07 6d86d26d6b375355,
g01 42fbb19e999a8b23, g02 6c6eeb8d59dfe5b5, g03 b51349741ec219c0,
s01 88771d00c1fb69ba, s02 55a7e81d576cb34b.

These hashes were re-baselined on the evening of Dec 4, 2026:
every frame changed because the first-person overlay (pistol
view sprite and center crosshair, see the second playtest fix
below) is now drawn into them. The change is rendering only;
the determinism proof is the event logs, which are
byte-identical to before (see that section). f07 was re-shot
at its documented viewpoint (0.3 cells from the door face)
because `make frames` does not produce it.

## Phase D: level diversity (Dec 4, 2026, evening)

Gizmo's P2 lane, taken at JD's invitation to choose the next
steps. The generator (gen/genlib.c, shared with the game)
gained two layout families beside the original spine, plus
secret nooks; the engine side only had to learn one new
grid character. Direction: JD. Implementation: Elfie.

- **Families.** SPINE (unchanged), LOOP (a ring corridor
  around a solid core on the start side, with a carved
  chamber when the core is at least 3x3), and ROOMS (carved
  rectangular rooms joined by corridors, key in a side room,
  exit in the far room). The family is drawn once per level
  from the level stream; retries stay inside the family. All
  families keep the full wall spine with the locked door as
  its only gap, so the door stays load-bearing everywhere;
  LOOP and ROOMS additionally pass an all-open-connected
  quality gate (every non-wall cell reachable from the start
  with doors open), so their extra structure can never strand
  a cell.
- **Secrets.** A 3-in-5 roll attaches a one to three cell
  nook, carved only where the target cell's neighbours prove
  solid rock all around except the entrance, so a nook can
  never pierce a thin wall or touch the door. The deepest
  cell holds a bonus pickup (medikit, then ammo, rarely
  armor). Nook floor is the new `*` grid character: the
  engine treats it as plain passable floor with no entity
  and no special rendering, and the verifier counts it as
  floor. A one-cell nook is entirely its pickup and shows
  no `*`.
- **Measured.** Stress: seed 20261204, 300 levels (SPINE
  91, LOOP 101, ROOMS 108; 169 with secrets), seed 777, 100
  levels (35/31/34; 54 with secrets). External doom_verify
  over all 400: 400 PASS, 0 FAIL, 0 door-bypassable. The
  300-level batch regenerated byte-identically. An
  ASan/UBSan generator batch ran clean. The deliverable
  seed 1337 batch (24 levels: SPINE 8, LOOP 7, ROOMS 9, 15
  secrets) is in gen/levels/.
- **Engine battery, this build.** Solve chains cross the
  families with zero generator skips: seed 1337 solved 5
  (ROOMS, SPINE, SPINE, ROOMS, ROOMS; final health 60, ammo
  70, armor 50), seed 424242 solved 10 (all three families;
  2 deaths), seed 20261204 solved 8 (four LOOP; 1 death).
  Looptest PASS, combattest PASS (armor arithmetic segment
  identical to Phase C). The Windows exe imports only
  KERNEL32, USER32, GDI32 and msvcrt. The README demo was
  recaptured from this build (seed 1337, ROOMS then SPINE,
  272 frames, 2 completions, 0 deaths).
- **Stream note.** The family draw sits mid-stream, so
  Phase D batches differ from Phase C batches at the same
  seeds; sizes, drawn earlier, are unchanged (the seed 1337
  size distribution is identical). Determinism within the
  build is exact, as always.
- **Review findings.** (1) First LOOP draft dealt the exit
  from the same shuffled pool as the start region's leftover
  cells; on small rings the exit could land on the start
  side, caught by the strict gate as a discard rather than a
  bad level, but wasteful and wrong by design: the exit now
  deals from its own exit-side pool. (2) The ROOMS exit link
  originally connected only the first exit-side room; when a
  second exit room stacked below it, the link now runs down
  the doorstep column to the far room, which is where the
  exit is dealt. (3) Secrets were the review's main worry
  and are safe by the neighbour proof, not by testing luck:
  a pocket cell qualifies only when every orthogonal
  neighbour except its entrance is wall, which a one-cell
  wall can never satisfy on its far side. The full stress
  and determinism runs above were executed after these
  fixes, on the final code.

## Playtest fix round (Dec 4, 2026, night)

JD's first hands-on session with the Phase D build (a
50-second screen recording) surfaced three issues. All three
were diagnosed to the line of code before anything was
changed, and all three fixes are presentation or front-end
work: the headless battery (solve chains on seeds 1337 and
424242, looptest, combattest) is byte-identical to the
Phase D build, event for event. The scripted fixture frames
are byte-identical too (hashes in the frame inventory
above): no fixture viewpoint has an exit in frame, so the
new marker changes none of them.

1. **Resize and maximize glitch (Win32).** Root cause:
   `win32_main.c` blitted the framebuffer with
   `StretchDIBits` to a hardcoded 1280x800 destination, and
   the window procedure had no WM_PAINT and no WM_SIZE
   handling at all, so any client area outside that fixed
   rectangle was painted by no one and kept stale pixels and
   desktop remnants (the dark strip along the right edge in
   the recording). Fix: the last frame now lives at file
   scope and every blit, from the main loop or from WM_PAINT,
   derives its destination from the current client rect: the
   framebuffer is scaled to fit with its aspect preserved,
   centered, and the rest of the client area is filled solid
   black first. WM_SIZE, WM_ENTERSIZEMOVE and WM_EXITSIZEMOVE
   invalidate the whole window, so a maximize or a drag
   repaint cleanly even while the game loop is stalled in
   the modal size/move loop.

2. **The mouse escaped the window (Win32).** Root cause:
   confinement was a per-frame afterthought. `mouse_capture`
   did `SetCapture` and hid the cursor but never called
   `ClipCursor` itself; the clip landed a frame later from
   the game loop, and the window procedure had no
   WM_SETFOCUS, WM_KILLFOCUS, WM_MOVE or WM_SIZE handling,
   so focus changes never re-applied or released it, and
   during a drag-resize the clip rect went stale exactly
   while the user was dragging. The game believed the mouse
   was captured while the cursor was free on the desktop;
   JD's clicks activated desktop icons and other apps. Fix:
   `mouse_capture` clips to the client rect (via
   `ClientToScreen`) immediately on engagement; the clip is
   re-applied on WM_SIZE, WM_MOVE and WM_SETFOCUS; clip and
   capture are both released on WM_KILLFOCUS and on window
   close, as they already were on Esc. Keyboard-only play is
   untouched.

3. **The "random teleport".** Root cause: legibility, not
   the trigger. The exit check in `game.c` was and is
   strictly on-cell (stepping onto the `X` cell), never a
   radius, so no gameplay change was needed or made. But
   `level.c` never turned `X` into an entity, so nothing in
   the renderer ever drew the exit: it read as plain floor,
   and `complete_level` swapped the level instantly, so a
   legitimate exit felt like a teleport to a new level. Fix:
   the parser now records the exit cell's center on the
   level (`exitx`, `exity`, `has_exit`; deliberately not an
   entity, so enemy indices in the event log can never
   shift), and the renderer draws a marker there: a green
   sign on a post with a white downward arrow, over a bright
   floor pad, in fixed RGB with the sprites' per-column
   depth test, readable at distance under any WAD palette.
   Both interactive front ends also show a "LEVEL N" banner
   (hud.c, `hud_draw_banner`) for about two seconds whenever
   a level starts, set from the EV_LEVEL_START callback and
   counted down per rendered frame: presentation only, and
   the headless front ends never draw it, so it cannot reach
   the event log.

4. **Bring your own WAD.** In double-click mode the loader
   now prefers a WAD the player owns and drops next to the
   exe, in this order: DOOM2.WAD, doom2.wad, DOOM.WAD,
   doom.wad, then the bundled freedoom2.wad, then
   assets/freedoom2.wad. A startup line names the WAD that
   was loaded. The bundled art mirrors the Doom II lump
   names, so an owned Doom II WAD is the drop-in match; a
   Doom 1 WAD is missing a few Doom II lumps, and
   `scene_build` names what it cannot find on stderr and
   falls back (wad.c already returns -1 rather than crashing
   on a missing lump; PLAYPAL and COLORMAP were already
   optional). Nothing copyrighted ships with the game: the
   loader only reads a file the player places there. Bench
   evidence: the headless solve of seed 1337 against the
   Freedoom file renamed to DOOM2.WAD is byte-identical to
   the bundled-WAD baseline (identical bytes, identical
   behavior), and the exe imports only KERNEL32, USER32,
   GDI32 and msvcrt. The in-exe preference run itself could
   not be executed on this bench: both Wine installs are
   broken at startup tonight (wineboot and the exe loader
   abort in Wine's own runtime init, before any project
   code), the same wall the Phase D round recorded. The
   preference chain is a first-existing-file scan in one
   small block of `win32_main.c`, verified by inspection;
   Sunday's workstation session runs the exe natively.

Review notes: the review pass also initialized
`entity.hit_flash` in the level parser (the game layer
zeroed it at install, but the scripted-frame path reads
levels without the game layer, so fixture renders could
read it uninitialized; presentation only, no log impact),
and hardened `mouse_clip` against an empty client rect
(a minimized window has no area to confine to).

## Integration: the 3D renderer, the 256-tick loop, and the comfort gate (Dec 4, 2026, night)

JD directed this round in chat: integrate the Phase E
true-3D renderer into the main game as the default, and put
the game loop on the Timing Handshake pattern. Three
addenda arrived from his playtests the same night: an
on-screen build stamp, an exit trigger refinement, a
Doom-idiom exit restyle, and a Doom status bar. A fourth
item arrived as a priority: JD played the fix-round build
with his own DOOM2.WAD and hit a rendering flicker strong
enough to cause him physical discomfort (his words: an
epileptic-type response, no fit, but real discomfort). That
became a comfort gate: this build does not ship with an
unexplained flicker. The investigation is section 6 below.

### 1. The 3D renderer, integrated

`src/render3d.c` is the Phase E polygon renderer (textured
quads, perspective-correct, per-pixel depth buffer, textured
floor and ceiling flats, yaw and pitch freelook, billboards)
adapted from the prototype in `../proto3d/` to the game's
own seams: its billboards are the game's live entities read
fresh every frame (taken entities vanish, a hit flashes
bright), an opened door cell draws the raised leaf, and the
billboard order is computed per frame. It sits behind the
same render seam as the DDA raycaster everywhere:

- Interactive front ends (Win32 and X11) default to the 3D
  renderer. `--raycast` selects the DDA raycaster;
  `--3d` names the default explicitly. The flags may sit
  anywhere on the command line.
- The choice is per level: each chained level builds both
  scenes, and the raycaster takes any level whose 3D scene
  cannot be built or has no wall texture. The build stamp
  (section 4) always names the renderer actually on screen.
- The headless front end takes the same flags: the scripted
  fixture frames and the solve snaps render through
  whichever renderer is selected, DDA by default there so
  the fixture hashes stay the historical ones.
- Gameplay is renderer-independent: the full headless
  battery (section 5) runs the same core either way, and
  the solve driver renders its snaps through the selected
  renderer without the events changing.

Pitch: under the 3D renderer the mouse also pitches the
view (Win32 front end; sensitivity shared with yaw, clamped
to about 77 degrees). Pitch is presentation only: it lives
on `player_t` beside the angle, the game core never reads
it, the shot stays in the plane, and the crosshair is drawn
at the projected aim row so it still marks where the pistol
points. Keyboard-only play is complete without it; the X11
front end has no mouse and keeps the pitch at zero.

### 2. The loop: 256 ticks, 30 frames, input latched twice

JD's spec, in his terms: control and input sampling at 256
ticks per second, frame sampling at 30 fps ("input sampled
at 256 makes 30 frames feel like 60"), and "implement it
just like LithoLattice's: sample the input at the beginning
of the main loop and the end of the main loop."

Both interactive front ends now run exactly that:

- The simulation advances in fixed ticks of 1/256 s
  (`GAME_TICK_RATE 256`) from an accumulator; at most one
  wall-clock second of ticks (256) runs per loop iteration,
  and any deeper backlog is dropped rather than spiraled.
- An input latch is the only input the sim ever sees. The
  sampler runs at the BEGINNING of the main loop and again
  at the END of it; each sample snapshots the keys and
  drains the accumulated raw mouse counts into the latch. A
  tick consumes the latch exactly as it stands at the tick
  boundary: fire, then mouse yaw and pitch, then keyboard
  turn, then the move, the same order the headless scripted
  driver uses. Mouse counts are consumed by the first tick
  that runs after they were latched, so motion is never
  applied twice and never waits for a frame.
- The renderer runs on its own clock at 30 fps and samples
  the latest committed sim state. Rendering never feeds
  back into the sim. Presentation-only interpolation was
  allowed by the brief if it stayed clean; it is NOT
  shipped: with input latched at 256 the committed state is
  never more than a tick stale at frame time, the proof
  below is exact without it, and an interpolator would be
  one more moving part between JD and the comfort gate.
- Headless modes keep their scripted-input determinism
  untouched; nothing about the loop reaches the event log.

Every gameplay constant that was expressed in ticks was
re-derived from its duration in seconds, so behavior at
256 TPS matches the design intent of the old 60 TPS rate:

| Constant | Meaning | At 60 TPS | At 256 TPS |
|---|---|---|---|
| `GAME_ENEMY_COOLDOWN` | seconds between one enemy's hits | 60 ticks (1.0 s) | 256 ticks |
| `GAME_WEAPON_COOLDOWN` | seconds between pistol shots | 15 ticks (0.25 s) | 64 ticks |
| `GAME_ENEMY_STEP_TICKS` | seconds between enemy steps | 30 ticks (0.5 s) | 128 ticks |
| `GAME_SHOT_FLASH_TICKS` | muzzle flash duration | 3 ticks (0.05 s) | 13 ticks |
| `GAME_HIT_FLASH_TICKS` | enemy hit flash duration | 6 ticks (0.10 s) | 26 ticks |

Movement speeds were already in cells per second and did
not change. The conversion is visible in exactly one
battery artifact: in looptest segment B the standing player
now dies at idle tick 2311 under 10 hits instead of tick
539 under 9 (the hit that lands depends on where the
cooldown boundary falls inside the segment); the segment
summary, damage 11, is identical. See gate (b).

Tick cost, measured with the new `--tickbench` mode (60
game-seconds, 15,360 ticks of scripted circular play with
enemies hunting, bench VM): seed 1337 runs 0.112
microseconds per tick (about 8.9 million ticks per second),
seed 424242 runs 0.127 microseconds per tick (about 7.9
million per second). The 256 TPS budget is met with roughly
four orders of magnitude to spare.

### 3. The exit: trigger and restyle

Trigger (Addendum 1): the exit no longer fires when the
player's position point enters the exit cell. It fires only
when the position is within `GAME_EXIT_RADIUS` (0.30 cell
units) of the exit cell's center. Justification: entering
the cell at its edge leaves the center 0.5 away, and a
corner graze about 0.71, so both stay inert; 0.30 means the
player's own disc (radius 0.2) covers the pad's center,
which reads as standing on the teleporter. Backing onto the
pad still counts once the center is covered: that is
deliberate, the pad is a place, not a facing test. The
headless solver walks cell centers, so completions are
unchanged; gate (b) covers this explicitly. The generator
was not touched (door-to-exit spacing is a separate later
tuning item).

Restyle (Addendum 2): JD's review of the fix round was
that the exit sign "doesn't look very doomy." The tall
sign, post and arrow panel are retired in both renderers.
The exit is now Doom's own level-exit device, a teleporter
pad: in the 3D renderer a low raised platform (a metal rim
in the wall texture, the WAD's GATE flat on top, lit
brighter than the floor around it); in the raycaster the
same GATE flat floor-cast onto the exit cell with the
sprites' per-column depth test. The pad stays unmistakably
findable (bright, textured, in-world) and reads as Doom
machinery. A WAD with no GATE or FLAT14 flat gets a
synthesized plate in palette space, so the exit is never
invisible. The LEVEL banner stays. The scripted fixture
frames are byte-identical to the previous round: no fixture
viewpoint has the exit cell's floor in frame, then or now,
so the frame inventory below is unchanged; the pad's first
in-frame proof is the integrated build's own frame
(`DoomInfinite-3D-Integrated.png`, captured from this
build's headless `--3d` mode, pitched down at the pad).

### 4. The status bar and the build stamp

The HUD (Addendum 3): JD's review was that the drawn HUD
"doesn't look very doomy" either. The interactive front
ends now draw Doom's classic status bar from the WAD's own
ST* lumps (`src/hud.c`): the STBAR strip across the bottom,
tall red STTNUM numerals for AMMO, HEALTH and ARMOR, the
percent signs, the key icon when the key is held, and the
hero's face in the center. The face is the WAD's STF set:
it bloodies through the five classic health bands as
health falls, glances left and right on a fixed cycle, and
grimaces (STFKILL0) for half a second after the player
takes damage. Which direction a hit came from is NOT shown:
the game reports damage without a direction, and inventing
one would be a lie in the HUD; that part of the classic bar
stays a stretch goal. The weapon view model now rests on
top of the bar, the way the classic view sits above its
bar. Level and deaths ride in small print inside the bar.
A WAD without the ST* lumps falls back to the older drawn
bar, unchanged.

The build stamp (Addendum 1): a line along the bar's
bottom edge names the game, the renderer on screen (3D or
DDA), the sim rate, and the build: `NANOTENSOR DOOM
INFINITE 3D SIM 256 TPS BUILD <hash>`, where the hash is
`BUILD_STAMP` in `src/build_stamp.h`, set at delivery time
to the source commit the shipped binaries were built from
(the stamp change and the rebuilt binaries land in the
following commit). JD's version discipline, in-game: any
screenshot or video names its own build. Presentation
only; the headless logs never see it. In the fallback bar
the stamp rides in the screen's top-left corner instead.

### 5. Determinism gates

Gate (a), self-consistency at 256 TPS: solve 1337 x5,
solve 424242 x10, looptest and combattest each ran twice;
all four event logs are byte-identical across the two runs.

Gate (b), outcome equivalence with the pre-integration
60 TPS build, now covering the rate change AND the exit
trigger change together:

- solve 1337 x5: summary `levels_solved=5 deaths=0 keys=5
  doors=5 skips=0 final_health=60 final_ammo=70 armor=50`,
  identical to baseline; the full event log is also
  byte-identical to the 60 TPS baseline.
- solve 424242 x10: summary `levels_solved=10 deaths=2
  keys=11 doors=10 skips=0 final_health=25 final_ammo=150
  armor=0`, identical to baseline; the log differs only in
  the ordering of DAMAGE events within a level (the same
  events, the same counts).
- looptest: PASS, summary `damage=11 heal=1 deaths=1 keys=1
  doors=1` identical to baseline; the segment B text
  reports the death at idle tick 2311 with 10 standing hits
  (baseline: tick 539, 9 hits), the cooldown-boundary
  artifact named in section 2.
- combattest: PASS; the segment texts carry the re-derived
  tick numbers (enemy steps at 128/256/384, hits at
  256/320/384; segment 2 hits at 872 and 1128), everything
  else identical.

The exit trigger change is inside gate (b)'s scope and
passed it: the solver walks cell centers, every baseline
completion still completes, and no summary moved.

### 6. The flicker investigation (the comfort gate)

Isolated by areas, then instrumented, per JD's doctrine.

Area 1, the present path: CONVICTED, and the root cause is
in the CURRENT shipped build (the fix round), not in this
round's work. The fix round's blit filled the whole client
area solid black and then stretched the frame over it, both
directly on the window DC, and the main loop presented as
fast as it could spin. The fill and the frame are two
separate paints; the display can catch the black in
between, and at an unthrottled loop rate that is a
full-screen black strobe. With the id WAD's high-contrast
art the strobe is at its most visible. Fix, in this build:
the frame is composed in an off-screen back buffer (black
fill for the letterbox, then the stretch) and presented
with a single BitBlt, so no intermediate state ever
reaches the glass; presentation is bounded to the 30 fps
render clock instead of the loop's spin; WM_PAINT repaints
go through the same back buffer. The X11 front end already
presented as a single XPutImage of the composed frame; it
now also re-puts the last composed frame whole on Expose.

Area 2, shading quantization shimmer: CHARACTERIZED, not
convicted. Both renderers shade by COLORMAP level from
distance (the raycaster in steps of 3.0 per cell, the 3D
renderer 2.6), so as the viewpoint moves, pixels cross
band edges and pop. This is Doom's own shading discipline
and it shimmers in the original engine too; it is not a
strobe and it does not fire on a still scene. Measured
with `--statictest` (below): a quarter-degree camera turn
changes 33.4 percent of pixels under the raycaster (max
channel delta 107) and 47.3 percent under the 3D renderer
(max delta 144), mostly single texel and single band
steps. At 256 TPS with 30 fps frames the viewpoint also
moves less per presented frame than it did in the shipped
build, so band crossings arrive less often.

Area 3, frame pacing: addressed by the same fix as area 1
(the shipped loop was unthrottled; this loop presents on a
30 fps clock with a bounded accumulator).

Area 4, per-frame full-screen effects: cleared. There are
none in the renderer: no palette shifts, no full-screen
flashes; the shot and hit flashes are small, tick-timed
sprite states.

The regression check is a new headless mode,
`--statictest <wad> <level>`, run here against
`levels/level1_noenemy.txt` (an enemy-free level: with
nothing able to move, the checks are exact):

- Same state rendered twice: byte-identical, both
  renderers (0 pixels differ). The renderers are pure
  functions of state; they generate no flicker of their
  own.
- A static scene rendered again after 256 ticks of zero
  input: byte-identical, both renderers, 0 events fired.
  Any delta on a static scene would have convicted the
  renderer; there is none.
- The micro-rotation band profile from area 2 above.

Review findings from this round, all fixed and re-run:
the ASan build caught a small heap leak in the headless
argv filter (the filtered argument array was never freed;
it is a stack array now), a snprintf truncation warning in
the HUD art loader (buffer widened), and the statictest's
first run counted the init-time LEVEL_START event against
its static check (an instrumentation error, not the game;
the counter now starts after init). After the fixes the
full battery above was re-run end to end, the fixture
frames re-rendered (unchanged), and ASan/UBSan runs of
statictest, solve and combattest are clean. The X11 front
end's scripted test passes under Xvfb (`x11 test ok (30
frames)`, both renderers); Xvfb on this bench needs
`-nolock` tonight because /tmp is full, a bench condition,
not a project one.

Honest limits: the Win32 exe cannot run on this bench
(Wine is broken at startup, the same wall as the previous
rounds), so the back-buffer present is verified by
inspection and by the mechanism it removes, and its native
confirmation waits for Sunday's workstation session, which
is also the confirming run for the flicker fix with JD's
own DOOM2.WAD: the id WAD is not on this bench, so the
content side was proven with Freedoom and the delta to the
id art reasoned from the mechanism (the strobe was in the
present path, which is WAD-independent). The exe imports
only KERNEL32, USER32, GDI32 and msvcrt, as before.

## P2 + P3: real-time audio and tick-indexed input (Dec 4, 2026, night)

Gizmo's research table named the two remaining seams between
the prototype work and the game: P3, mouse movement and
weapon firing were not part of any tick record, so a human
session could not be replayed; P2, the sound engine existed
only as an offline renderer and a separate player. This
round closes both, in the order P3 then P2, and re-runs the
integration gates over the result.

### P3: the tick-indexed input record (src/input.c)

Every front end now feeds one shared latch, and the sim
consumes nothing but `tick_input_t` records, one per tick:

- The key-derived fields (forward, strafe, turn, speed) are
  stored quantized in milli-units (1000 = 1.0). The states a
  sampler can produce are already discrete, and every one of
  them is exact in milli-units: 3200/1000.0 is the same
  double as the literal 3.2, so the quantization changes no
  arithmetic anywhere. The mouse fields are the raw counts
  themselves, already integers. Fire is 0 or 1.
- The latch discipline is unchanged (the Timing Handshake
  pattern): input is sampled at the beginning of the main
  loop and again at the end; a sample replaces the key
  fields and adds the raw mouse counts delivered since the
  last sample; a tick consumes the latch as it stands at the
  tick boundary, in the order fire, mouse, keyboard turn,
  move. Mouse counts are drained by the first tick that
  consumes them and are never applied twice.
- `input_apply_tick` is the one application path, shared by
  the Win32 front end, the X11 front end, and the headless
  drivers. The per-front-end copies of the latch and the
  step are gone.

The record format is text, one line per tick:

```
# NanoTensor Doom: Infinite input record v1
# rate 256
seed 1337
<tick> <fwd_m> <strafe_m> <turn_m> <speed_m> <fire> <mdx> <mdy>
```

The header names the session's seed (or a level file path);
tick indices are sequential from 0 and the file ends at end
of session. The Win32 front end records a live session with
`--record <file>`. The headless driver replays any record
with `--replay <wad> <recordfile>`.

The proof is `--inputtest`: a synthetic sampler (a pure
function of the sample index, standing in for the OS)
injects rotating key phases and formula mouse counts into
the latch at irregular intervals (batch sizes cycle 7, 3,
11, 5, 8 ticks), ticks consume and record, and the record
is then replayed. The two event logs are byte-identical,
whole stdout against whole stdout:

- Seed 1337: 23,040 ticks, 131 events (two key pickups, a
  door, a death and restart, the pistol fired dry), live
  log identical to replay log.
- Seed 424242: 12,288 ticks, 140 events (six deaths, a key,
  ammo spent to zero), live log identical to replay log.

A session is now its input record: what the sim consumed
can be written down, replayed, and diffed.

### P2: the sound module (src/audio.c)

The soundlab engine moved into the game: the song parsers
(SMF in midi.c, MUS in mus.c, one shared event list in
song.c), the GENMIDI bank (genmidi.c), and the two-operator
FM synth (opl.c), plus the WAD's DS* digital samples for
effects. Music comes from the loaded WAD: level N starts at
slot (N-1) mod 32 of the Doom II rotation (D_RUNNIN first)
and walks forward to the first lump the WAD actually
carries; a lump is dispatched by its magic, "MUS\x1a" to the
MUS parser (an owned DOOM2.WAD) and "MThd" to the MIDI
parser (Freedoom). The track loops. Effects are decoded
from the DMX lump format, resampled by linear
interpolation to the output rate, and mixed under the
music; a WAD missing a lump simply has no such effect. M
toggles mute in the Win32 front end.

The full event-to-lump map (added Dec 4, 2026, the full
sound round). Every entry rides the same queue-claim call
as the original three; a claim that finds the voice pool
full drops silently, and a lump the WAD does not carry
stays silent: no synthesized substitute is ever made.

| Game event | Lump | Voice |
|---|---|---|
| EV_SHOT | DSPISTOL | the pistol |
| EV_DOOR_OPEN | DSDOROPN | the door |
| EV_HEAL, EV_AMMO_PICKUP | DSITEMUP | the pickup |
| EV_KEY, EV_ARMOR_PICKUP | DSGETPOW | key and armor, the powerup class |
| EV_DAMAGE | DSSGTATK, then DSPLPAIN | the bite that lands, and the marine's hurt grunt |
| EV_DEATH | DSPLDIE | the marine's death cry, before the level restarts |
| EV_ENEMY_HIT | DSPOPAIN | an enemy takes a hit |
| EV_ENEMY_DOWN | DSSGTDTH | an enemy goes down |
| EV_LEVEL_COMPLETE | DSTELEPT | the exit teleport pad |

The pain grunt needs no throttle of its own: EV_DAMAGE
fires only when a hit actually lands, and the sim lands
hits on its enemy-cooldown discipline, so the grunt can
never machine-gun. The enemy family is the pinky set the
engine's enemy art belongs to (sight DSSGTSIT and attack
DSSGTATK; pain DSPOPAIN and death DSSGTDTH are the shared
monster lumps). Two honest limits: enemy sight has no
voice, because the sim emits no aggro event and adding one
would change the event stream the determinism gates hash;
and there is no weapon-pickup voice (DSWPNUP), because the
sim has no weapon-pickup event. Freedoom carries every
lump above except DSPLDIE, so a Freedoom death is silent;
DOOM2.WAD carries them all. The audio debug narration
names each new lookup the same way it names the original
three. All gates (solve 1337 x5, solve 424242 x10,
looptest, combattest, inputtest both seeds, audiotest
identity, statictest both renderers) re-ran twice and are
byte-identical to the pre-round baselines.

The synth was restructured first: `opl_stream_fill` renders
a song a chunk at a time into the caller's buffer, and the
offline `opl_render` is now a wrapper over the stream. The
refactor is proven, not assumed: the wrapped render of
D_RUNNIN hashes to SHA-256
507d9b99f1931c8bd7a4a9a1a79c9a8f596c63fff0b33597aad2c4956ffdd5c9,
byte-identical to the pristine soundlab render, and chunked
stream fills at 1, 7, 100, 1024, 44100 and 65536 frames are
each byte-identical to the one-shot render. (The stream
itself carries no end fade; the offline renderer's 10 ms
fade is applied by the wrapper, and the game loops the raw
stream.)

The non-blocking architecture, stated plainly:

- The simulation thread never calls into the synth, never
  parses a song, and never waits on anything in the module.
  Its whole contact with audio is three atomic-only calls
  from the event callback: a track request per level (one
  atomic store, one atomic increment), an effect per shot,
  door or pickup (one atomic claim of a queue slot, dropped
  if the queue is full), and the mute toggle (one atomic
  store).
- A dedicated audio thread owns everything expensive. It
  watches the request counter, parses the level's song from
  the WAD itself, starts queued effects, renders music and
  effects into a lock-free single-producer/single-consumer
  ring buffer (65,536 stereo frames), and idles when the
  ring is full.
- The output side consumes the ring: on Windows, the main
  loop refills finished waveOut buffers from the ring; the
  headless audio test drains it with a consumer thread.
  When the consumer asks for more than the ring holds, it
  receives what there is plus silence, and the shortfall is
  counted as underrun, never waited out. Nothing in the
  game core knows the module exists; the front ends hook it
  to the same event callback that prints the log.

The proof is `--audiotest`: solve mode with the engine
attached exactly as the Win32 front end attaches it
(producer thread, consumer thread, the same callback
hooks). Its stdout is solve's stdout byte for byte: seed
1337 over 5 levels, identical to the plain solve log,
which is itself identical to the pre-round baseline. A
separate flow check ran the engine standalone for three
seconds: track D_RUNNIN, 124,928 frames produced, 59,392
real frames drained at playback pace, the only underrun
the first buffer served before the first chunk landed,
and the drained music correlates 0.9999 with the direct
stream render of the same song. In the audio test itself
the solve finishes in milliseconds on this bench, faster
than the consumer's second wake, so its own drain count is
not the evidence; the flow check is.

### Gates, re-run after the round

- All four headless batteries (solve 1337 by 5 levels,
  solve 424242 by 10, looptest, combattest), two runs each:
  byte-identical across runs, and byte-identical to the
  pre-round baselines captured before any edit. Outcome
  equivalence with the pre-round build is therefore exact,
  stronger than the integration round's summary-level bar.
- Tick cost: 0.163 us per tick measured tonight on a
  throttled bench (about 6.1M ticks per second against 256
  needed); the sim sources are untouched by this round.
- The exe imports only KERNEL32, USER32, GDI32, WINMM and
  msvcrt (WINMM is the audio output, new this round).

### Honest limits

- Native confirmation of the audio waits for Sunday's
  workstation session: Wine is broken on this bench, so the
  waveOut path is verified by inspection and by the
  headless rehearsal of the same producer, ring and drain
  code, not by a native run. The same session is the first
  run with JD's DOOM2.WAD, whose MUS lumps will be the MUS
  parser's first real-world test (it is validated on a
  hand-built stream; Freedoom's lumps are all SMF).
- The X11 front end is silent. It runs the same sim and
  prints the same logs through the same latch, without the
  audio thread, rather than faking parity.
- The music loop restarts the song at its end plus the
  two-second decay tail; there is no crossfade. A level
  whose WAD carries no lump from the rotation is silent for
  that level.

## Audio fix round: the late pistol and the missing music (Dec 4, 2026, late night)

JD's first native playtest of the P2 + P3 build (stamp
49B3228), on his own PC with his own DOOM2.WAD, produced the
project's first native audio data. Two issues, both taken as
gold:

### Issue 2 first, because it is convicted: effect latency

JD's ear: about a second between the click and the pistol.
The mechanism is arithmetic, not mystery. An effect is mixed
at the producer's write position in the ring, and the first
build let the producer fill the whole ring: 65,536 frames at
44,100 Hz is 1.49 s of rendered-ahead audio, so a shot could
be mixed up to a second and a half into the listener's
future. Behind it sat the output queue, 4 waveOut buffers of
2048 frames, another 186 ms. Worst case about 1.67 s; JD
heard about one. Convicted by the numbers and the ear
together.

The fix bounds the distance between the write position and
the playhead at both ends:

- The producer may now render at most AUDIO_LEAD_FRAMES
  (1024 frames, about 23 ms) ahead of the consumer's read
  position (`audio_produce` returns 0 at the bound; the
  ring's 65,536-frame capacity stays, as a reservoir the
  policy never fills).
- The Win32 output queue is 3 buffers of 1024 frames
  (about 70 ms worst case). The main loop refills finished
  buffers every iteration (about a millisecond), so the
  short queue stays fed.

New worst-case effect latency, by construction:
1024 + 3 x 1024 = 4096 frames = about 93 ms, plus whatever
the OS audio stack adds on its own side of waveOut. The
sim's contact with audio is unchanged (the same three
atomic-only calls); all mixing still happens on the audio
thread.

### Issue 1: no music with DOOM2.WAD, and the bench's honest limit

JD heard no music at all, and Elfie's analysis of his
55-second gameplay recording agrees: no music anywhere in
the capture, while the effect bursts are present at the two
firing sequences. The music path produced nothing on the
Win32 / DOOM2.WAD route. SFX work, so the audio thread, the
ring and the output pipeline all function; what fails is
specific to the music chain (track selection, MUS parsing,
GENMIDI, or the stream) with that WAD.

Isolated by areas, then instrumented, per doctrine. The
bench cannot load JD's WAD, so the bench built the closest
reproductions, all driven through the real engine path
(request, produce, drain, measure):

- A hand-built MUS lump written to the published spec
  (melody, bass, percussion): parses, streams, renders at
  61% of full scale.
- A feature matrix of nine MUS variants adding, one at a
  time and then all together, the real-MUS features the
  hand-built lump lacked: multi-byte delays, pitch bends,
  system events, note-ons without a volume byte, every
  controller number, percussion, thousands of events. All
  nine parse and render.
- A realistic MUS: Freedoom's own D_RUNNIN (8,758 SMF
  events) converted to a genuine 23,852-byte MUS lump with
  8,579 events. Parses and renders at 52% of full scale,
  through the threaded producer as well as the direct path.
- GENMIDI parsing and the fallback bank: verified with the
  bank the bench has.

So the MUS parser, the stream and the engine are exonerated
for every MUS input the bench can construct, including
real musical data. What the bench cannot reach is the two
things that are actually different in JD's run: the bytes of
his DOOM2.WAD (its MUS lumps and its GENMIDI bank) and the
native environment. And here the code itself carries a real
conviction: **the shipped module had no diagnostics at all.**
Every failure in the music chain (a lump not found, a parse
error, a stream that would not open, a bank that fell back)
was swallowed silently by design of the rotation walk, so
the failure, whatever it was, could not speak. That is the
root cause of the silence being undiagnosable, and it is
fixed:

- With the environment variable DOOM_AUDIO_DEBUG set, the
  module logs to stderr: what `audio_init` found (GENMIDI
  parse or fallback, each effect sample), and for every
  track request, each lump tried with its size, its magic,
  its parse result or the parser's own error text, the
  opened stream's length, and the chosen track's first
  second rendered peak (which separates "the stream renders
  silence" from "the stream renders and the output side
  loses it"). Off by default; the game's event logs are
  untouched either way, and the gates below prove it.

What Sunday's native session must confirm, in order: run
the new build once with DOOM_AUDIO_DEBUG=1 and JD's
DOOM2.WAD, and read the transcript. If a lump's magic is
neither MUS nor MThd, the transcript shows the bytes. If a
parse fails, it shows the parser's reason. If the track
opens and its first-second peak is healthy but nothing is
heard, the fault is downstream of the synth, in the native
output path, and the hunt narrows there. No parser change
was made speculatively: the evidence does not convict the
parser, and this house does not fix what it has not
convicted.

### Gates, re-run after this round

- All four headless batteries (solve 1337 by 5, solve
  424242 by 10, looptest, combattest) plus both inputtest
  seeds, two runs each: byte-identical across runs and
  byte-identical to the pre-round baselines captured before
  any edit.
- Audio on/off identity: `--audiotest` stdout equals
  `--solve` stdout byte for byte, with Freedoom (SMF) and
  with the realistic converted MUS WAD, debug flag off and
  on (the debug transcript goes to stderr only).
- The exe imports only KERNEL32, USER32, GDI32, WINMM and
  msvcrt, unchanged.

### Honest limits

- The latency figure is a construction bound, not a native
  measurement: Sunday's session is its first native check,
  and the OS audio stack's own latency sits outside it.
- The missing music is instrumented, not yet convicted:
  the conviction needs one native run with the debug flag
  and JD's WAD, which only Sunday's session can give. The
  bench's exoneration of the parser covers every MUS input
  it could build, including a full converted song; it does
  not cover the actual bytes of DOOM2.WAD.

## Settings: DoomInfinite.ini (Dec 4, 2026, late night)

JD's direction, from the audio hunt itself: the debug flag
should not need an environment variable he has to set in a
console. Settings like it live in an INI file beside the
exe, edited as plain text. So the game grew a settings
module (src/settings.c, src/settings.h): a small hand-written
parser, pure C, no dependencies, that reads `DoomInfinite.ini`
once at startup in the interactive front ends.

The keys, each optional, each defaulting to the shipped
behavior:

| key | default | effect |
|---|---|---|
| `audio_debug` | 0 | the sound module's stderr diagnostics (audio.h) |
| `seed` | 1337 | the endless-mode seed of a no-argument (double-click) launch |
| `renderer` | 3d | the starting view: `3d` or `raycast` |
| `mute` | 0 | start muted; M still toggles in game |
| `wad` | (scan) | a WAD path used as written, in place of the double-click folder scan |
| `record` | (none) | write a tick-indexed input record of the session |

Format: one `key = value` per line, `#` and `;` comment
lines, whitespace tolerated, key names and the renderer
value case-insensitive, booleans as 0/1, on/off, true/false
or yes/no. Unknown keys are ignored; a line that cannot be
understood is skipped. When the diagnostics are on, the
module names the lines and keys it stepped over, on stderr;
when off, it is silent.

The rules that keep it honest:

- **Latched once, at startup.** The front ends load the file
  before the window opens and before the first tick, and
  nothing reads it again. The sim never sees it: the
  settings latch the way input latches, once, at a boundary.
- **Precedence: command line, then INI, then default.**
  --seed, --raycast/--3d, --record and the positional WAD
  all win over the file, key by key. The one exception is
  `audio_debug`: the older DOOM_AUDIO_DEBUG environment
  variable, when present at all, still forces the
  diagnostics on over the file, so the Sunday audio protocol
  (run with DOOM_AUDIO_DEBUG=1) works exactly as written in
  the audio fix round above. The INI makes the variable
  unnecessary, not unheard.
- **Headless never loads it.** The headless driver does not
  link the parser's caller at all: a stray INI in a folder
  cannot reach a solve, a test or a replay. Proven below,
  not just claimed.
- **First run: the game writes the file itself** (added
  later the same night, JD's direction, from the classic
  Windows INI behavior he remembers). When no
  DoomInfinite.ini exists anywhere the loader looks, the
  loader writes one, beside the executable when a directory
  is given: the shipped sample's exact text, embedded in
  settings.c, every key commented at its default, and then
  reads it. The write is create-exclusive, so an existing
  file, even an empty one, is never overwritten; a failed
  write is silent and the game proceeds on the defaults.
  The console notes the creation the way it notes a read
  ("no settings file; wrote the defaults to ..."), and
  settings_t.created carries the fact. Headless never
  creates one either: the loader is its only caller, and
  headless does not call it.
- **There is no `replay` key.** Replay is a headless driver
  mode, and headless ignores this file by design; an INI key
  for it would be a knob connected to nothing. `record`
  ships because the Win32 front end has the matching
  --record, and the INI fits its design exactly.
- **The X11 front end takes only `renderer`.** It has no
  sound to mute or debug, no double-click mode to seed, and
  no record; the other keys are read and quietly unused
  there, and the file's header in play/ says which keys do
  what where it matters (the Win32 front end is the play
  target).

A documented sample ships in play/DoomInfinite.ini with
every key commented out, verified to parse to the exact
defaults: the play folder's behavior is unchanged by its
presence. The sample's header also states the first-run
rule above; the file the game generates for itself is that
sample, byte for byte (verified by diff when the
generation landed, in the status bar round below).

### Gates, re-run after this round

- All four headless batteries (solve 1337 by 5, solve
  424242 by 10, looptest, combattest) plus both inputtest
  seeds, two runs each: byte-identical across runs and
  byte-identical to the pre-round baselines captured before
  any edit.
- Audio on/off identity: `--audiotest` stdout equals
  `--solve` stdout byte for byte, with Freedoom (SMF) and
  with the realistic converted MUS WAD, debug flag off and
  on (the debug transcript goes to stderr only).
- Stray-INI immunity: with a DoomInfinite.ini carrying
  aggressive values (debug on, seed 999999, raycast, mute,
  a nonexistent WAD, a record path) sitting in the working
  directory, the headless solve is byte-identical to the
  baseline. The file was removed after the check.
- The parser itself: exercised directly against full,
  partial, malformed and absent files, the directory-first
  lookup, and the shipped sample (a verified no-op).
- The exe imports only KERNEL32, USER32, GDI32, WINMM and
  msvcrt, unchanged.

### Honest limits

- The Win32 front end's settings paths (an INI WAD actually
  loading, a muted start, a record written from the INI) are
  verified by construction and by the parser tests, not by a
  native run: the bench cannot run the Windows build (its
  Wine is broken), so JD's next double-click is their first
  native check, the same standing limit as the audio rounds.
  The console names the settings file it read, so a wrong
  file is visible at a glance.

## Status bar geometry, the top debug strip, and the self-written INI (Dec 4, 2026, late night)

JD's second native playtest of the night (his own
DOOM2.WAD, the audio fix build) found the status bar's
numbers standing in each other's seats. His screenshot,
with health 100, ammo 48, armor 0 and the key held, showed
it exactly: the ammo number sat where the health number
belongs, the two ran together, health's percent sign
crowded the face box, the armor percent hung at the bar's
right edge in the ammunition-list zone, the key icon stood
inside the armor panel, and the build stamp scribbled
across the AMMO label at the bar's bottom left. His orders
with the screenshot: put the numbers in their right spots,
and move LV 1, DEATHS 0 and the rest of the debug
information to the top of the screen, level and deaths in
the top right corner, where it is easier to read.

### What was wrong, geometrically

The old placements were constants chosen by eye: ammo
ending at frame x 150, health at 288, armor at the frame's
right edge (W - 8), all 14 px below the bar's top (7 in the
bar's own space, where the number row belongs at 3), the
face at the frame's center, the key icon and the LV/DEATHS
small print both inside the armor well, and the stamp along
the bar's bottom edge over the AMMO label. Almost every
constant was wrong in the same direction: too far right
and too low.

### The derivation

Positions were derived from the WAD's own art, not from
the old constants and not from memory: a bench probe
decoded Freedoom's STBAR and the ST* glyph pics with the
project's own WAD reader and measured them.

- STBAR's panel interiors (320x32 space, from the divider
  columns and the dark wells at the number band): AMMO
  well x 1..44 (divider at 45), HEALTH well x 46..104
  (divider at 105), FRAGS panel x 106..140, face recess
  x 145..174 (frame dividers 141..144 and 175..177),
  ARMOR well x 178..235 (divider at 236), key column
  x 237..247, ammunition list x 274..315.
- The labels baked into the art confirm the wells: AMMO
  at x 8..35, HEALTH at 55..91, FRAGS at 109..138, each
  centered under its own well.
- Glyph metrics: STTNUM0..9 and STTPRCNT are 13x16 pics
  with their ink filling the cell; STFST00 is 24x29 with
  patch offsets (-5,-2); STKEYS0 is 7x5.
- The number row: the wells' number band and the classic
  anchors agree on y 3 in bar space (the tall-number row
  of the classic layout sits 3 px below the bar's top).

The layout the code now draws (frame space, 640x400, the
bar at 2x across the bottom):

- AMMO: digits right-aligned ending at x 88, the ammo
  well's right edge. A full 3-digit count spans the well.
- HEALTH: the percent sign ends at x 208, the health
  well's right edge; the digits end one advance to its
  left. 100% spans x 98..208, inside the well (92..208),
  clear of the face recess (290..348).
- ARMOR: the percent sign ends at x 470, the armor well's
  right edge; digits one advance left, on the same
  baseline as every other number (bar top + 6, the y 3
  row at 2x).
- draw_tall takes its metrics from the loaded pics (cell
  = the STTNUM pic's width, advance = cell + 1 unit), so a
  WAD whose tall digits are a different width still lands
  its numbers in the wells; nothing about 13 or 26 or 28
  is hardcoded anymore.
- The face hangs on the classic anchor (143, bar top) by
  its own patch offsets: the point the offsets name lands
  on the anchor, which puts Freedoom's 24 px face at
  x 296..342, centered in its recess. The grimace pic is
  placed by its own offsets the same way.
- The key icon takes the classic blue-key slot in the key
  column: (239, 3) in bar space, (478, bar top + 6) in
  frame space, when the key is held.

### The debug strip, relocated

Per JD's order, the build stamp and the LV/DEATHS
readouts moved from the bottom of the screen to the top:
the stamp at the top left, LV n and DEATHS n right-aligned
at the top right, both in the small built-in font with a
one-pixel dark shadow so they read over bright walls. One
shared helper (hud_draw_debug) draws the strip for both
HUD forms, so the status bar and the no-art fallback agree
exactly. Nothing debug-related remains at the bottom of
the screen; the fallback's bottom strip is back to one row
of vitals (health, ammo, armor, key), vertically centered
in its 26 px.

### The self-written INI

The same round carries JD's follow-up to the settings
work: the game now generates DoomInfinite.ini on a first
run (the rules are stated in the Settings section above
and in the sample's own header). Bench proof, through the
X11 front end, which shares the loader: a first run in an
empty folder wrote the file and noted it on the console,
and the written file is byte-identical to the shipped
sample in play/ (diff clean); a second run read an
existing file with a real setting in it and left every
byte untouched; an existing empty file was likewise left
untouched; when the executable's folder already held the
file, it was read from there and nothing was written to
the working directory; and the headless driver, run in an
empty folder, created no file, and run beside a stray INI
with aggressive values still solved byte-identically (the
immunity proof, re-run with the generation in place).

### Gates, re-run after this round

- Solve 1337 by 5, solve 424242 by 10, looptest,
  combattest, both inputtest seeds and the audiotest
  identity, two runs each: byte-identical across runs and
  byte-identical to the pre-round baselines captured
  before any edit. Presentation only, as ordered: the
  sim, the tick stream and the event logs never saw a
  changed byte.
- The statictest passes under both renderers, and the 11
  scripted fixture frames re-render byte-identical (they
  carry no HUD; the view itself is untouched).
- Before and after frames of the same scene (level 1
  start, JD's screenshot state) were captured under both
  renderers at the internal 640x400 and verified again
  upscaled 3x the way the Win32 front end presents them:
  every number in its well, every label clear, the debug
  strip at the top. The after frames ship with the build.
- The exe imports only KERNEL32, USER32, GDI32, WINMM and
  msvcrt, unchanged.

### Honest limits

- The geometry was derived from Freedoom's STBAR, the
  shippable art, whose layout mirrors the classic bar the
  numbers were designed for. DOOM2.WAD's own STBAR shares
  that layout (it is the original the mirror copies), and
  draw_tall reads the glyph widths from whichever WAD is
  loaded, but the native side-by-side with JD's WAD is,
  as ever, his next playtest; the bench cannot run the
  Windows build.
- The fallback bar's single vitals row is a judgment call
  within JD's order (the strip keeps its 26 px height, so
  the weapon's rest height is unchanged).

## Menu and Difficulty (Dec 4, 2026, late night)

The game now opens on a launch menu in Doom's own manner,
built from the loaded WAD's assets, and difficulty is a set
of continuous parameters with presets, sliders, and a
per-level ramp, not just labels.

### The menu

Win32 interactive launches (double-click, or no headless
mode) start window, framebuffer, and audio first, then run
the menu phase before any level exists. Screens: MAIN (NEW
GAME, OPTIONS, DIFFICULTY, QUIT), a difficulty select
(GENTLE, STANDARD, RELENTLESS, CUSTOM, reached from NEW
GAME, which starts the run on selection, or from the main
menu's DIFFICULTY entry, which sets and returns), and
OPTIONS (the four difficulty sliders plus a SOUND on/off
toggle mirroring the mute key). Keys: Up/Down move, Left/
Right adjust a slider, Enter selects, Esc backs out (and
quits from the top level). Mouse menu navigation is not
implemented; the keyboard is the Doom way and is what the
menu documents.

Art comes from the loaded WAD: TITLEPIC as the background,
dimmed to 55 percent as Doom dims it, the M_DOOM banner,
the M_NGAME, M_OPTION, and M_QUITG entry patches, and the
animated M_SKULL1/M_SKULL2 cursor (the pair alternates
every 16 menu frames). There is no M_DIFF lump in Doom, so
the DIFFICULTY entry and all screen text fall back to the
WAD's STCFN font, and if a WAD lacks even that, to the
built-in 3x5 glyph font the HUD already carries. Freedoom
0.13 ships every lump used here (menutest inventory:
titlepic, m_doom, m_ngame, m_option, m_quitg present,
both skull frames, 68 STCFN glyphs). A WAD with none of
them still gets a working text menu; nothing in the menu
path can crash on a missing lump. The menu is drawn into
the shared 320x200 framebuffer and presented through the
same back buffer as the game, so it does not depend on
the 3D/raycast selection, which takes effect when the run
starts. The X11 front end does not run the menu; it starts
the run directly, as before.

Menu music: opening the menu requests the WAD's title
track through the same track machinery the levels use
(audio_request_title): the candidates are D_DM2TTL (Doom
II) then D_INTRO (Doom 1), first lump found wins, played
looping. Starting the run hands track selection back to
the level rotation. A WAD with no title lump leaves the
menu silent. M toggles mute in the menu, and the OPTIONS
sound toggle is the same flag.

Headless proof: `--menutest <wad> <outdir>` drives the
menu with scripted keys and captures PNG frames of the
main, difficulty, and options screens; it also prints the
art inventory above and confirms a slider move lands on
CUSTOM and marks the settings dirty.

### The difficulty model

difficulty_t (src/difficulty.h) carries four continuous
parameters, latched once at run start and printed in the
run's log header by every front end:

- enemy_damage_scale (default 1.0): contact damage is
  round(10 x effective scale), minimum 1, so STANDARD is
  exactly the 10 the game has always dealt.
- enemy_density_scale (default 1.0): scales the counts
  the generator's dressing scatter places for enemies.
- pickup_scale (default 1.0): scales medikit, ammo, and
  armor counts the same way, so combat feasibility tracks
  density.
- ramp_per_level (default 0.0): when nonzero, the damage
  and density scales grow per level. The effective scale
  on level N is base x (1 + ramp)^(N-1), computed by
  repeated multiplication from the level number alone
  (never accumulated across a session), so records and
  replays reproduce it exactly. Pickups do not ramp.

Generation scaling lives in genlib (gen_set_scales):
counts are drawn from the seeded stream exactly as
always, then scaled with round-half-up (scale_count). At
scale 1.0 the count passes through untouched and the
stream position is unchanged, which is why STANDARD
generation is byte-identical to the pre-round game.
Every generated level still passes the generator's own
verification and the game's strict re-verification on
install, at any scale.

Slider ranges: damage 0.1 to 3.0, density 0.1 to 2.0,
pickups 0.5 to 2.0, ramp 0 to 0.10. Presets set the
sliders: GENTLE (0.5, 0.7, 1.3, 0), STANDARD (1.0, 1.0,
1.0, 0), RELENTLESS (1.5, 1.3, 1.0, 0.02). Moving any
slider off a preset's values makes the state CUSTOM.

Three ways in, one latch: menu presets, menu sliders,
and INI keys (difficulty = gentle|standard|relentless|
custom, plus enemy_damage_scale, enemy_density_scale,
pickup_scale, ramp_per_level). Command line still wins
where it speaks. When the menu changes difficulty or the
sound toggle, the Win32 front end writes the difficulty
keys back into DoomInfinite.ini on run start or quit,
preserving every other line of the file verbatim; if no
INI exists, the first-run default file is created first
and then updated. The simulation never reads settings;
values latch before the first tick, so determinism is
untouched.

Records carry the run's difficulty: the record header
gains a `# difficulty dmg=... den=... pick=... ramp=...`
comment line only when the difficulty is not STANDARD
(so standard records are byte-identical to before, and
old readers skip the comment harmlessly). Replay reads
it back, restores the parameters, and prints an
`input difficulty ...` line. Proof: a real gate record
with the RELENTLESS header inserted replays to a log
that differs from the same record without the header,
and two such replays are byte-identical.

### Gates

The headless battery (solve 1337 x5, solve 424242 x10,
looptest, combattest, inputtest on both seeds, audiotest
with the audiotest == solve identity, and both record
logs) ran twice after this round: every output
byte-identical to the pre-round baselines in both runs.
Headless modes run at STANDARD by definition.

Non-default stress: `--diffstress <wad> <seed> <n>`
plays a chain at RELENTLESS with the ramp. Seed 1337,
200 levels, exit 0. The play phase (the standard solver,
which never shoots) genuinely completed 8 levels before
the ramp outscaled it on level 9, where effective contact
damage is 18 per hit and every retry dies at the same
step, deterministically. The completion phase then
proved the generation contract on a fresh chain: all 200
levels generated at their per-level RELENTLESS scales,
installed with zero skips (every level passed the game's
strict re-verification), and completed through the real
engine, lookahead included.

### Honest limits

Native menu and menu-music confirmation rides the same
Sunday workstation audio session as the rest of the
audio path; the bench cannot run the Win32 front end
(Wine is broken here), so the menu is verified by the
headless menutest captures and by construction. The
title-track request uses the level track machinery, so
it inherits that path's open questions until Sunday. X11
has no menu (above). The difficulty select's CUSTOM row
shows the live slider values; the summary under the list
shows the highlighted preset's numbers, or the live
values when CUSTOM is highlighted.

Crew thanks recorded: JD thanks every crew that worked the night of Dec 4, 2026, for their efforts and their work.

## Layout

```
proto/
  PROTO.md          this file
  Makefile
  assets/           Freedoom 0.13.0 zip, freedoom2.wad, license, credits, checksums
  src/              all C source
  levels/           palette-headed levels and movement scripts
  frames/           rendered verification frames
  wadtool, headless, doom_x11, doom_win.exe
                    built binaries (Linux x86-64 and the
                    Windows cross-build)
```

The Glimmer generation run in `../runs/` and the ASCII raycaster
in `../raycast/` were not touched by this work.
