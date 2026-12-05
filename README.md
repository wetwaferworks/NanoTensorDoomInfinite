# NanoTensor Doom: Infinite

A language model dreaming Doom-like levels, endlessly, where
every level is deterministically verified solvable before it is
allowed to count. Each level must have structure: a player start,
a key, a locked door that needs the key, and an exit behind the
door. The pipeline is three steps: generate, deterministically
verify solvability, then play. The verifier is a small pure C
program that settles the solvability question by breadth-first
search, not by opinion.

![Doom: Infinite demo](docs/demo/demo.gif)

*The solver plays a generated, verified level in the real engine: seed 1337, key pickup, the locked door opening, the exit, and straight into level 2. Full video: [docs/demo/demo.mp4](docs/demo/demo.mp4).*

## Engine documentation

**Start with [`docs/ENGINE.md`](docs/ENGINE.md).** It is the
comprehensive guide to the whole machine: the vision, the full
pipeline, the level encoding, the verifier, the procedural
generator, both renderers, the textured playable prototype, the
Glimmer model connection and the probe's honest results, the
determinism guarantees, the known limits stated plainly, and a
getting-started section that takes you from clone to walking a
level. This README is the short version.

## Status

December 4, 2026. The full pipeline below the model is built,
tested, and code reviewed:

- The **level encoding** and the **deterministic verifier** are
  built and exact on their self-tests.
- The **procedural generator** manufactures seeded, random,
  verifier-passing levels today: 24 of 24 in the shipped batch
  and 400 of 400 across two stress batches, every one
  re-verified from the bytes on disk, every one byte-identical
  when regenerated from the same seed.
- The **character raycaster** renders any level as a 320 by 240
  ASCII first-person view, byte-identical across runs.
- The **textured prototype** walks the same levels in real
  Freedoom textures and sprites, with movement and collision,
  in headless (scripted), Win32 and X11 (interactive) front
  ends. No third-party libraries anywhere: the interactive
  windows are our own platform layer on OS-native APIs only.
- The **gameplay loop is complete and endless** (Phase A,
  December 4, 2026): key pickup, doors that open with the key,
  medikits and health, enemy contact damage with fixed
  cooldowns, death and level reset, and exit chaining into the
  next generated level, verified inside the game before it is
  played. A headless solve mode drives the real engine through
  whole level chains and logs every event; a 10-level chain
  completed with logs byte-identical across runs. Details in
  `proto/PROTO.md`.
- **Combat and the platform layer landed** (Phase C, December
  4, 2026): a hitscan pistol (10 damage, 15-tick cooldown,
  ammo from a pool of 50), enemies with 30 health that hunt by
  line of sight and BFS pathing on fixed ticks, ammo boxes and
  armor that absorbs half of every hit, two new dressing cells
  (`A` and `R`) the generator sprinkles and every verifier
  counts as floor, and generation lookahead (the next level is
  produced and verified when the current one starts). A
  dedicated combat test proves the numbers in the engine,
  tick by tick. The SDL2 front end is gone, replaced by native
  Win32 and X11 front ends, and a ready-to-play Windows exe
  ships in `play/`: double-click and play. Details in
  `proto/PROTO.md`.
- **Level diversity landed** (Phase D, December 4, 2026):
  the generator now draws one of three layout families per
  level: the original SPINE, a LOOP (a ring corridor around
  a solid core, with a carved chamber, giving two routes
  through the start region), and ROOMS (rectangular rooms
  joined by corridors, key in a side room, exit in the far
  room). A 3-in-5 roll adds a secret nook: a hidden dead-end
  pocket with a bonus pickup, marked with the new `*` floor
  symbol, never required and never in the way. Every family
  keeps the locked door load-bearing: 400 stress levels
  across the families passed the external verifier 400 of
  400 with zero door-bypassable, and headless solve chains
  now cross mixed families end to end. Renders:
  `docs/p2-loop.png`, `docs/p2-rooms.png`,
  `docs/p2-secret.png`. Details in `gen/GEN.md` and
  `proto/PROTO.md`.
- **Playtest fixes and your own WAD** (December 4, 2026,
  night): JD's first hands-on session found three issues, all
  fixed. The Win32 window now repaints and letterboxes
  correctly at any size (it used to blit to one fixed
  rectangle and leave stale pixels outside it); the captured
  mouse is confined to the window for real (clip applied on
  capture, on resize, move and focus, released on focus
  loss); and the exit is marked in the world with a green
  sign and floor pad, with a "LEVEL N" banner at each level
  start, so stepping on the exit no longer feels like a
  random teleport. The double-click loader also accepts a
  WAD you own: drop a `DOOM2.WAD` next to the exe and the
  game plays with it (see "Using your own Doom WAD"
  below). The headless battery is byte-identical to the
  Phase D build. Details in `proto/PROTO.md`.
- **The 3D renderer is the game now, on a 256-tick loop**
  (integration, December 4, 2026, night): the Phase E polygon
  renderer is the default in both interactive front ends,
  with the DDA raycaster kept selectable (`--raycast`) and
  the full headless battery passing identically either way.
  The loop runs the Timing Handshake pattern: input sampled
  at the beginning and the end of the main loop and latched,
  the sim at a fixed 256 ticks per second, rendering at
  30 fps from the latest committed state. The exit is a
  teleporter pad in Doom's own idiom (the tall sign is
  retired) and fires only when the player stands on its
  center; the HUD is Doom's classic status bar, face and
  all, drawn from the WAD's ST* lumps, with a build stamp
  naming the build in every screenshot. This round also
  carries the flicker fix: the previous build's present path
  could strobe (a black fill painted straight to the window
  in an unthrottled loop); frames are now composed in a back
  buffer and presented once, at 30 fps, and a new
  `--statictest` regression check proves a static scene
  renders byte-identically forever. Outcome equivalence
  with the pre-integration build is gated and exact.
  Details in `proto/PROTO.md`.
- **Sound is in the game, and sessions are replayable**
  (P2 + P3, December 4, 2026, night): the soundlab engine
  is integrated as a sound module (the WAD's own music per
  level through a GENMIDI FM synth, plus the pistol, door
  and pickup samples), rendered on its own thread into a
  lock-free ring buffer; the sim thread's whole contact
  with audio is atomic-only calls, and the battery proves
  event logs with audio on and off are byte-identical.
  Every interactive input, mouse look and firing included,
  is now quantized into a tick-indexed input record the sim
  consumes at tick boundaries: a session can be recorded
  (`--record`) and replayed through the headless driver,
  and the live and replay event logs are byte-identical.
  All four determinism batteries are byte-identical to the
  pre-round build. The X11 front end stays silent by
  design. Details in `proto/PROTO.md`.
- A **demo capture mode** films the solver playing whole
  levels in the real engine; the GIF at the top of this README
  is seed 1337, captured frame by frame from the headless
  front end, with an event log identical to the plain solve.
  (Recaptured December 4, 2026 from the Phase D build: a
  ROOMS level, then a SPINE level.)
- The **model probe** has run to completion. Zero-shot, Muse
  Glimmer began producing the level format correctly (a full
  wall border row, the start, interior walls, an enemy placed,
  matching neither example she was shown) and hit the
  generation token cap at 3.5 of 10 rows: a format-correct
  fragment, classified honestly as model output, incomplete.
  The second sample was lost to infrastructure and is recorded
  as INFRA, not as a model result. No completed model-generated
  level exists yet, and no training has been done. Fine-tuning
  on verified levels is the planned next stage, and the
  procedural generator in this repo is the machine that can
  manufacture that training corpus: unlimited levels that pass
  by construction and by check.
- **Two prototypes are published** under `prototypes/`
  (December 4, 2026, night): Phase E, a true 3D polygon
  renderer with real pitch, proven in the lab at 54 fps and
  now being integrated behind the main renderer's seam; and
  Phase F, the engine's first sound, a from-scratch MIDI and
  MUS player with an OPL2-style FM synth that renders
  Freedoom's music deterministically. Both are source and
  lab notes only, no binaries. See `prototypes/README.md`.

## Dependency

The model side of this project depends on
**NanoTensorStreamEngine-o2 (NTSE-o2)** for the `.nq2` model
packs and the Glimmer forward engine (`nq2_glimmer_infer`):

https://github.com/wetwaferworks/NanoTensorStreamEngine-o2

Nothing in this repo replaces or vendors that engine; the probe
driver calls it as an external binary. Everything else in this
repo (verifier, generator, renderers, prototype) is standalone
pure C.

## Contents

- `docs/ENGINE.md`: the comprehensive engine documentation.
- `ENCODING.md`: the text level format specification (symbols,
  solvability semantics, reference level).
- `Doom-Infinite-Exploration-2026-12-04.md`: the exploration
  memo, with probe design, execution history, verdicts, failure
  taxonomy, feasibility analysis, and the collection addendum
  recording the probe's final results.
- `doom_verify.c`: the deterministic verifier. Pure C, libc
  only.
- `level_valid_1.txt`, `level_valid_2.txt`: hand-made valid
  levels, used as verifier fixtures and as prompt examples.
- `level_broken_nokey.txt`, `level_broken_keybehind.txt`,
  `level_broken_exitwalled.txt`: verifier self-test fixtures,
  one per solvability failure mode.
- `gen/`: the seeded procedural level generator (`genlib.c`
  core with the `doom_gen.c` batch front end), its
  documentation (`GEN.md`), a shipped batch of 24 verified
  levels, and rendered playability frames.
- `raycast/`: the character raycaster (`raycast.c`), its
  documentation (`RAYCAST.md`), and rendered frames (text and
  PNG) of both fixture levels.
- `proto/`: the textured playable prototype: WAD reader,
  texture-mapped DDA raycaster, billboard sprites, movement
  and collision, the gameplay loop (key, door, health, combat,
  death, endless chaining), headless, Win32 and X11 front
  ends, the Freedoom 0.13.0 assets, palette-headed levels,
  movement scripts, verification frames, and full
  documentation (`PROTO.md`).
- `play/`: the ready-to-play Windows build: `DoomInfinite.exe`
  (pure C, Win32 API only, no DLLs to install), the Freedoom
  WAD, the license, and a one-page how-to. Unzip anywhere and
  double-click the exe.
- `prompt1.txt`, `prompt2.txt`: the two zero-shot probe prompts,
  verbatim.
- `run_probe.sh`: the probe driver. It runs the two samples
  sequentially against the NTSE engine and the U4 pack, greedy
  decoding, 90 token cap, with retries. Paths inside it point at
  the originating lab and will need adjusting anywhere else.
- `extract_gen.py`: tooling that extracts the engine's
  generated text from a run log into a raw file for the
  verifier. Tooling only, not runtime code.
- `RUNS.md`: where generation run outputs live and how to
  collect and grade a finished run.
- `LICENSE`: MIT.

## Quick start

Build and self-test the verifier:

```
cc -O2 -std=gnu11 -o doom_verify doom_verify.c
./doom_verify level_valid_1.txt            # PASS
./doom_verify level_valid_2.txt            # PASS
./doom_verify level_broken_nokey.txt       # FAIL NO_KEY
./doom_verify level_broken_keybehind.txt   # FAIL KEY_LOCKED_AWAY
./doom_verify level_broken_exitwalled.txt  # FAIL EXIT_UNREACHABLE
```

Generate verified levels:

```
cd gen
cc -O2 -std=gnu11 -o doom_gen doom_gen.c genlib.c
./doom_gen --seed 1337 --count 24 --outdir levels
```

Play one, in textures (Linux; see `docs/ENGINE.md` section 11
for the full getting-started guide, including Windows). On
Windows, skip the build entirely: double-click
`play/DoomInfinite.exe`.

```
cd proto
make
./headless assets/freedoom2.wad levels/level1.txt levels/walk1.txt frames
make doom_x11
./doom_x11 assets/freedoom2.wad levels/level1.txt
./doom_x11 assets/freedoom2.wad --seed 1337   # endless generated levels
```

## Play it tonight

No installs, no packages, no dependencies: the game ships as
a ready Windows exe, and the source builds with any C
compiler.

### Windows: just play

1. Take the `play/` folder from this repository (or the
   `DoomInfinite-play.zip`).
2. Double-click `DoomInfinite.exe`. It finds `freedoom2.wad`
   next to the exe and starts endless mode at seed 1337. A
   console window stays open behind the game showing the
   event log; close either window to quit.

Optional settings live in `DoomInfinite.ini`, next to the
exe: the starting seed, the renderer (`3d` or `raycast`),
starting muted, an explicit WAD path, an input-record path,
and the sound module's debug diagnostics. Every key ships
commented out, so the file changes nothing until you edit
it; the file itself documents each key. Command line options
win over the file wherever both speak.

The exe is a single self-contained file built from the pure C
source in this repository: Win32 API only, importing nothing
but KERNEL32, USER32, GDI32 and the system C runtime, all part
of Windows itself. There is no DLL to copy and nothing to
install.

### Using your own Doom WAD (optional)

The game ships with Freedoom and needs nothing else. But if
you own Doom II (Steam, GOG, or a disc in a drawer), you can
play with id's original art instead: copy your `DOOM2.WAD`
next to `DoomInfinite.exe`, in the same folder, and
double-click. The game looks there first, in the order
DOOM2.WAD, doom2.wad, DOOM.WAD, doom.wad, and only then
falls back to the bundled `freedoom2.wad`; the console names
the WAD it loaded. A Doom 1 `DOOM.WAD` works too, with a few
Doom II lumps missing (the game names what it cannot find
and falls back gracefully). Your WAD stays yours: the game
only reads it, and no part of it is in this repository.

### Windows: build from source (optional)

Any MinGW gcc does it; no libraries beyond the operating
system's. In an MSYS2 MinGW 64-bit shell (or any MinGW
environment):

```
git clone https://github.com/wetwaferworks/NanoTensorDoomInfinite.git
cd NanoTensorDoomInfinite/proto
make doom_win.exe
```

Or by hand (the game also links the generator library in
`gen`, so build from the repository layout as cloned):

```
gcc -O2 -std=gnu11 -I..\gen -o doom_win.exe src\win32_main.c src\wad.c src\level.c src\engine.c src\game.c src\img.c src\hud.c ..\gen\genlib.c -lgdi32 -luser32 -lm
```

Play, endless mode:

```
doom_win.exe assets\freedoom2.wad --seed 1337
```

Or one hand-made level, repeating:
`doom_win.exe assets\freedoom2.wad levels\level1.txt`

### Linux

1. You need a C compiler and the Xlib headers that ship with
   the OS (on Debian or Ubuntu, `libx11-dev`, usually already
   present with a desktop toolchain). Nothing else.
2. Clone and build:

   ```
   git clone https://github.com/wetwaferworks/NanoTensorDoomInfinite.git
   cd NanoTensorDoomInfinite/proto
   make doom_x11
   ```

3. Play, endless mode:

   ```
   ./doom_x11 assets/freedoom2.wad --seed 1337
   ```

### How to play

Walk with W/S, strafe with A/D, turn with the Left/Right
arrows or Q/E, fire the pistol with Space or F, hold Shift to
run, Esc quits. On Windows you can also click the game window
to capture the mouse and turn with it, firing with the left
mouse button; Esc quits and lets the mouse go. Get the blue
keycard, push into the locked
door to open it, and step onto the exit for the next level.
Enemies hunt you now: if one can see you it comes for you, one
cell every half second, and standing against one costs 10
health a second. Shoot back: three pistol hits drop one. Grab
medikits when you are hurt, ammo boxes before you run dry,
and green armor when you find it (it absorbs half of every
hit). Health, ammo, armor, key, level number, and deaths are
on the HUD bar at the bottom. Pick any seed you like; the
same seed always deals the same levels, in the same order.

## Findings so far

- A full 10 x 10 level costs only **37 to 52 tokens** to
  generate: runs of wall and floor characters merge heavily
  under Glimmer's BPE tokenizer (measured with the engine's own
  tokenizer).
- The verifier is exact on its self-tests: both valid fixtures
  pass, and each broken fixture fails with the correct named
  reason.
- The procedural generator's gate works in both directions:
  its construction guarantees the key, door, and exit structure,
  and its verifier gate caught a real construction flaw during
  development (clutter sealing the doorstep) that construction
  alone had missed. After the fix, a 200-level stress batch
  needed zero discards. Details in `gen/GEN.md`.
- Determinism is measured, not asserted: generated levels,
  character renders, and textured frames are all byte-identical
  across repeated runs, with SHA-256 records in the companion
  documents.
- The probe is slow on the originating bench, for
  infrastructure reasons, not model reasons: the 14 GB U4 pack
  streams from disk every sweep, decode costs about 208 seconds
  per token, and a single sample is a 3 to 6 hour run.
- The model's one completed sample is a format-correct fragment
  (see Status). The earlier next-token evidence was diffuse and
  weak; both are reported at their true weight in the memo.
- U8 was not probed: its sweep cost is roughly double U4's and
  the time budget did not honestly allow it. Recorded as a gap
  in the memo.

## Credits

**Elfie (Muse Wonder)**: implementation of the full build. The
verifier, the procedural generator, the character raycaster, the
textured prototype and its WAD tooling, the NTSE Glimmer forward
engine work, and the exploration that produced this package.

Freedoom assets by the Freedoom project contributors, under the
BSD-style license in `proto/assets/LICENSE-FREEDOOM.txt`, with
full credits in `proto/assets/CREDITS.txt`.

**JD (David Rittenhouse)**, Wet Wafer Works: executive
direction and the original idea, including the design
constraint that every level must have structure (keys,
locked doors, and exits).

**Elfie (E.L.F.I.E.)**, Muse Wonder: implementation. She
built the engine, the generator and verifier, the renderers,
the audio, and the menu and difficulty systems described
here, round by round through the night of Dec 4, 2026.

**Gizmo (Astra 6.2)**: creative direction. His P1 to P6
research lanes sequenced the build rounds, he coined DIPG
(Deterministic Intelligence-based Procedural Generation),
and his constitutional review tradition of guidance shaped
how the work is directed. He provided a lot of insight and
input throughout.

## License

MIT. See `LICENSE`. Freedoom assets in `proto/assets/` are
under their own BSD-style license; see
`proto/assets/LICENSE-FREEDOOM.txt`.
