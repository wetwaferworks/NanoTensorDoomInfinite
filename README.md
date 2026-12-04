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
  and 200 of 200 in a stress batch, every one re-verified from
  the bytes on disk, every one byte-identical when regenerated
  from the same seed.
- The **character raycaster** renders any level as a 320 by 240
  ASCII first-person view, byte-identical across runs.
- The **textured prototype** walks the same levels in real
  Freedoom textures and sprites, with movement and collision,
  in headless (scripted) and SDL2 (interactive) front ends.
- The **gameplay loop is complete and endless** (Phase A,
  December 4, 2026): key pickup, doors that open with the key,
  medikits and health, enemy contact damage with fixed
  cooldowns, death and level reset, and exit chaining into the
  next generated level, verified inside the game before it is
  played. A headless solve mode drives the real engine through
  whole level chains and logs every event; a 10-level chain
  completed with logs byte-identical across runs. Details in
  `proto/PROTO.md`.
- A **demo capture mode** films the solver playing whole
  levels in the real engine; the GIF at the top of this README
  is seed 1337, captured frame by frame from the headless
  front end, with an event log identical to the plain solve.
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
  and collision, the gameplay loop (key, door, health, damage,
  death, endless chaining), headless and SDL2 front ends, the
  Freedoom 0.13.0 assets, palette-headed levels, movement
  scripts, verification frames, and full documentation
  (`PROTO.md`).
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
for the full getting-started guide, including Windows):

```
cd proto
make
./headless assets/freedoom2.wad levels/level1.txt levels/walk1.txt frames
sudo apt install libsdl2-dev   # for the interactive build
make doom_sdl
./doom_sdl assets/freedoom2.wad levels/level1.txt
./doom_sdl assets/freedoom2.wad --seed 1337   # endless generated levels
```

## Play it tonight

Exact steps, from clone to walking. The only dependency is
SDL2 for the interactive window; everything else, including
the Freedoom assets, is in the repository.

### Windows (MSYS2)

1. Install MSYS2 from https://www.msys2.org and open the
   "MSYS2 MinGW 64-bit" shell.
2. Install the toolchain and SDL2:

   ```
   pacman -Syu
   pacman -S mingw-w64-x86_64-gcc mingw-w64-x86_64-SDL2 mingw-w64-x86_64-pkg-config git make
   ```

3. Clone and build (from the `proto` directory; the game also
   links the generator library in `gen`, so build from the
   repository root layout as cloned):

   ```
   git clone https://github.com/wetwaferworks/NanoTensorDoomInfinite.git
   cd NanoTensorDoomInfinite/proto
   make doom_sdl
   ```

   The Makefile finds SDL2 through pkg-config. If you prefer
   to compile by hand:

   ```
   gcc -O2 -std=gnu11 -I..\gen -o doom_sdl.exe src\sdl_main.c src\wad.c src\level.c src\engine.c src\game.c src\img.c src\pngw.c ..\gen\genlib.c -lmingw32 -lSDL2main -lSDL2 -lm
   ```

   Either way, put `SDL2.dll` (from
   `C:\msys64\mingw64\bin\SDL2.dll`) next to `doom_sdl.exe`.

4. Play, endless mode:

   ```
   doom_sdl.exe assets\freedoom2.wad --seed 1337
   ```

   Or one hand-made level, repeating:
   `doom_sdl.exe assets\freedoom2.wad levels\level1.txt`

### Linux

1. Install a C compiler and SDL2 development files, e.g. on
   Debian or Ubuntu: `sudo apt install build-essential libsdl2-dev git`
2. Clone and build:

   ```
   git clone https://github.com/wetwaferworks/NanoTensorDoomInfinite.git
   cd NanoTensorDoomInfinite/proto
   make doom_sdl
   ```

3. Play, endless mode:

   ```
   ./doom_sdl assets/freedoom2.wad --seed 1337
   ```

### How to play

Walk with W/S, strafe with A/D, turn with the Left/Right
arrows or Q/E, hold Shift to run, Esc quits. Get the blue
keycard, push into the locked door to open it, mind the
enemies (standing against one costs 10 health a second), grab
medikits when you are hurt, and step onto the exit for the
next level. Health, key, level number, and deaths are on the
HUD at the top left. Pick any seed you like; the same seed
always deals the same levels, in the same order.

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

**JD (David Rittenhouse)**, Wet Wafer Works: initial direction
and the original idea, including the design constraint that
every level must have structure (keys, locked doors, and exits).

## License

MIT. See `LICENSE`. Freedoom assets in `proto/assets/` are
under their own BSD-style license; see
`proto/assets/LICENSE-FREEDOOM.txt`.
