# NanoTensor Doom: Infinite, Random Level Generator

Date: 2026-12-04. Lab: `~/workspace/nanotensor/doom-lab/gen/`.
Built at JD's direction (Dec 4, 2026): an algorithmic generator
that manufactures random levels for the textured prototype,
seeded and deterministic, every level verifier-PASS by
construction and by check, playable the moment it is written.
This is the procedural half of NanoTensor Doom: Infinite. The
model half (Glimmer generating levels herself) is still cooking
in `../runs/`; when she is ready, she takes over this same job
through the same verifier door.

Pure C, libc only. The generator uses no floating point, no
`rand()`, and no time seeds anywhere.

## The guarantee, in one sentence

Every emitted level is split by one complete wall spine whose
only gap is the locked door, with the key on the start side and
the exit behind the door, and the finished file is re-read from
disk and re-verified before the generator will call it done.

## Design

### PRNG

splitmix64, implemented in the source. Pure uint64 arithmetic,
so the stream is identical on every platform. `rand_below` is
rejection sampled (no modulo bias, still fully deterministic).
Level `i` of a batch runs on a stream seeded only from
(master seed, i), with one warm-up draw; a discarded attempt
continues that level's own stream and can never shift any other
level. Same seed and flags, byte-identical files, anywhere.

### Layout: spine and clutter

Generation works in a canonical orientation (vertical spine),
then transposes half the levels (stream's choice) so batches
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
   still reachable afterwards; otherwise it is reverted.
   Clutter therefore can never trap the start, the key, or the
   exit. The two doorstep cells beside the door are never
   walled (see review finding 1), so the door always opens
   onto open floor on both sides.
4. Placement: the regions' open floor cells are collected,
   shuffled on the stream, and dealt out: `S` and `K` from the
   start region, `X` from the exit region, then enemies `E`
   (2 to 5, up to 7 on the largest grids) and health `H`
   (1 to 3) from the remaining floor of both regions.
5. Dressing (Phase C): the last draws of the attempt sprinkle
   the combat pickups on leftover open floor: ammo `A` modestly
   (1 to 2 boxes) and armor `R` rarely (a single suit in one
   level out of four). The draws come after every placement
   above, so the geometry, palette and `S`/`K`/`X`/`E`/`H`
   placement of a level are exactly what the pre-Phase-C
   generator produced for the same seed; only `.` cells become
   `A` or `R`. Both count as open floor for the verifier gate,
   so the construction guarantee is untouched.

Sizes: W and H are drawn per level from [10,16], or fixed with
`--size WxH`.

### Layout families and secrets (Phase D)

The spine above is now one of three layout families. The
family is drawn once per level from the level's own stream,
after the palette and orientation draws; a discarded attempt
retries inside the drawn family, so a retry can never change
which family a level belongs to. All three families keep the
same hard spine: a complete wall column whose only gap is the
locked door, the key on the start side, the exit behind the
door. The door is load-bearing in every family by
construction, and the strict gate below proves it again on
every attempt.

- **SPINE**: the original family, unchanged. Two open regions
  with connectivity-preserving clutter.
- **LOOP**: on the start side, a ring corridor is carved
  around a solid core, so the start region offers two routes
  between its areas (the alternate routes of Gizmo's P2 lane).
  When the core is at least 3x3, its interior is carved as a
  small chamber with one stream-chosen doorway off the ring
  and a guard enemy inside. The exit side keeps the spine
  family's clutter. The ring lives entirely on the start side
  of the spine, so it can never route around the door: both
  ring directions end at the same doorstep. Key and start are
  dealt onto the ring itself; a quality gate (every open cell
  of the level reachable from the start with doors open) is
  enforced on top of the strict verifier gate.
- **ROOMS**: the interior starts solid and only architecture
  is carved: two or three stacked rooms on the start side, one
  or two on the exit side, each pair of stacks sharing a
  vertical corridor column, rooms joined by corridors through
  the bands between them. The door sits on the main path; the
  key is dealt in the last start-side room (a side room off
  the entry room), the exit in the far exit-side room, and the
  exit room is linked from the doorstep by a corridor along
  the door row or down the doorstep column. Rooms of at least
  3x3 may hold a single pillar. The same all-open-connected
  quality gate applies.

**Secrets.** After a level passes its gates, a 3-in-5 stream
roll may attach one secret nook. A candidate pocket cell must
prove it is a dead end in solid rock: every orthogonal
neighbour except the entrance must be wall, which by
construction means a nook can never pierce a one-cell wall
(the far side of a thin wall is floor, never wall), never
touch the door, and never open a second route anywhere. The
nook extends one to three cells in a straight line, each
extension cell re-proving the same condition, and the deepest
cell receives a bonus pickup (medikit most often, then ammo,
rarely armor). Nook floor is written with the new `*` symbol
(see `../ENCODING.md`); a one-cell nook is entirely its
pickup, so it shows no `*`. The secreted grid is re-run
through the strict gate and the connectivity gate; on any
objection the un-secreted level stands. A secret is never
required for completion and never blocks anything: it is
pure bonus, the way Doom secrets are.

One honest consequence: the family draw sits in the middle of
the level stream, so Phase D batches differ from Phase C
batches at the same seeds. Determinism within the build is
exact (see the Phase D results below); the stream layout is
part of the build, as it was when Phase C appended its
dressing draws.

### Palette

Each level draws its `@wall`, `@door`, and `@enemy` names from
fixed tables in the source. Every entry was verified against
the wadtool inventory of the prototype's Freedoom 0.13.0
freedoom2.wad (963 textures; sprite listing for the A1 frames),
and every wall and door pick is 128 units tall, the height the
prototype renderer treats exactly.

- Walls (32): STARTAN3, COMPBLUE, COMPSTA1, COMPTILE,
  TEKWALL1, TEKWALL4, TEKWALL5, TEKWALL6, BROWN1, BROWN96,
  CEMENT1, CEMENT5, GRAY1, GRAY4, METAL, BRICK1, BRICK5,
  STONE2, STONE3, MARBLE1, MARBLE2, BSTONE1, ICKWALL1,
  ICKWALL3, WOOD1, WOOD3, WOOD5, ASHWALL2, STARG1, SHAWN1,
  ZIMMER1, SKIN2.
- Doors (10): BIGDOOR2, BIGDOOR3, BIGDOOR4, SPCDOOR1,
  SPCDOOR2, SPCDOOR3, SPCDOOR4, ZDOORF1, ZDOORB1, ZELDOOR.
- Enemies (13): TROO, POSS, SPOS, SARG, HEAD, SKUL, FATT,
  CPOS, PAIN, CYBR, BOSS, BOS2, SPID.

### The verification gate (proof after construction)

Two independent checks stand between an attempt and a file:

1. **Pre-write, in memory.** An internal copy of the
   doom_verify logic: structure counts (exactly one S, one X,
   at least one K and one D), phase 1 BFS with doors locked
   (a key must be reachable), phase 2 BFS with doors open
   (the exit must be reachable). The generator adds one
   stricter rule of its own: the exit must NOT be reachable
   with doors locked, so the door is load-bearing, which the
   lab verifier reports as a note but does not require.
   A failed attempt is discarded and generation retries on
   the same stream, bounded by `--max-tries` (default 1000);
   if the bound is ever exhausted the batch aborts with an
   error rather than emitting anything unverified.
2. **Post-write, on the final bytes.** The file is re-read
   from disk, its grid extracted exactly the way doom_verify
   extracts it (first maximal run of at least 4 equal-length
   symbol-only rows), and the same checks run again. A
   post-write failure deletes the file and aborts the batch.
   In the runs below this never came close to firing; it
   exists so the gate covers the bytes, not the intention.

As an external cross-check, the lab's own `doom_verify`
binary was also run over every level of the final batch and
the stress batch (results below). It agreed everywhere,
including its load-bearing note: no generated level lets the
exit be reached without the key.

## Usage

```
cc -O2 -std=gnu11 -o doom_gen doom_gen.c genlib.c
./doom_gen --seed 1337 --count 24 --outdir levels
./doom_gen --seed 42 --count 1 --size 16x16 --outdir levels
```

The generator core (PRNG, construction, verification gate,
palette tables) lives in `genlib.c` and `genlib.h` since the
Phase A build: `doom_gen.c` is the batch command line over it,
and the game itself calls the same `gen_produce()` to
manufacture the next level at run time, with the same stream
discipline, so a level produced in game is byte-identical to
the same (seed, index) produced here. The extraction was
mechanical and was proven by regenerating the shipped batch
byte for byte.

Files are named `gen_s<seed>_i<index>_<W>x<H>.txt` in the
output directory. The batch report (produced count, attempts,
discards, size distribution) prints to stdout.

## Results (2026-12-04, post-review build)

**Deliverable batch** (in `levels/`): seed 1337, 24 requested,
24 produced, 24 attempts, **0 discards**. Sizes: 10x10:2,
10x11:1, 10x14:1, 11x10:1, 11x11:1, 11x12:1, 11x14:1, 11x16:1,
12x11:1, 13x12:1, 13x14:1, 13x16:1, 14x10:1, 14x12:1, 16x11:2,
16x12:2, 16x13:1, 16x14:1, 16x16:3.

**Stress batch**: seed 777, 200 levels, 200 attempts,
0 discards. External `doom_verify`: **200 PASS, 0 FAIL,
0 door-bypassable**.

**Final batch external check**: 24 PASS, 0 FAIL,
0 door-bypassable.

**Sanitizers**: a 60-level batch (seed 99) under
AddressSanitizer and UndefinedBehaviorSanitizer ran clean.

**CLI edge cases**: missing args, a non-numeric seed, count 0,
size 9x10, and size with trailing junk all exit 2 with a usage
or value error; `--size 16x16` and a hex seed (`0xDEAD`) work.

### Determinism proof

Seed 1337, count 24, generated twice into separate
directories: **all 24 files byte-identical** (SHA-256 lists
compared, no differences). The post-review build also
reproduced the pre-review batch byte for byte, which is why
the frames below, rendered before the review fixes, still
stand for the shipped batch. Sample hashes:

- `gen_s1337_i000_11x16.txt`:
  `b39d9df87930af75afc6d34056fe605896b53944bc87bf616093f40b99933e84`
- `gen_s1337_i002_16x14.txt`:
  `022beddfc8d16c73b49a1c1982428d7c352336584dba7f104f5914523a3e8d42`
- `gen_s1337_i003_16x16.txt`:
  `2a36d47bfb3d35a0b4316bc6b3ae68088628de54c09cfa9f6b2945ded89259ec`

## Results (2026-12-04, Phase C build)

The Phase C generator adds the `A`/`R` dressing step above;
everything else in the pipeline is unchanged.

**Deliverable batch** (in `levels/`, regenerated): seed 1337,
24 requested, 24 produced, 24 attempts, **0 discards**. Same
size distribution as the Phase A batch (sizes are drawn before
placement and did not move). The batch carries 37 `A` cells
and 7 `R` cells across its 24 levels. External `doom_verify`
over the batch: **24 PASS, 0 FAIL**. An ASan/UBSan build of
the generator produced a byte-identical batch.

**Stress batch**: seed 777, 200 levels, 200 attempts,
0 discards. External `doom_verify`: **200 PASS, 0 FAIL**.

**Backward compatibility**: stripping `A` and `R` back to `.`
in the new batch's grids reproduces the Phase A batch byte
for byte, all 24 files: the dressing step changed no geometry,
no palette, and no earlier placement. The pre-Phase-C batch
files themselves still verify identically under the updated
verifier (24 PASS, 0 FAIL, the same verdicts as before `A`
and `R` existed).

Sample hashes (Phase C batch):

- `gen_s1337_i000_11x16.txt`:
  `2ed89ea008dbc9197d9467cc3173440619965f9d829e0dfd0678ffc080366e5c`
- `gen_s1337_i002_16x14.txt`:
  `62ee327ac982713e198665c7629427038db828981659cd9f8cb21a25f0dcb617`
- `gen_s1337_i003_16x16.txt`:
  `17c52c62b6528976734d6262e059dbfb0df2e78ca7c308434916f0fe6e08af26`

The six frames under Playability proof were re-rendered from
the Phase C batch (same scripts, same bearings) and came out
byte-identical to the Phase A frames: no `A` or `R` cell falls
inside any of the six scripted views. The frame hashes below
therefore stand unchanged.

## Results (2026-12-04, Phase D build)

Phase D is Gizmo's P2 lane (level diversity): the three
layout families and the secrets described in the Design
section above. Direction was JD's ("you decide some of the
next steps... wow me with something"); implementation by
Elfie.

**Deliverable batch** (in `levels/`, regenerated): seed 1337,
24 requested, 24 produced, 24 attempts, **0 discards**. The
size distribution is identical to the Phase C batch (sizes
are drawn before the family). Families: **SPINE 8, LOOP 7,
ROOMS 9**; **15 of 24 levels carry a secret nook**. External
`doom_verify` over the batch: **24 PASS, 0 FAIL, 0
door-bypassable**.

**Stress batches**: seed 20261204, 300 levels, 308 attempts
(8 discards): SPINE 91, LOOP 101, ROOMS 108; 169 levels with
a secret nook (56 percent). Seed 777, 100 levels, 104
attempts (4 discards): SPINE 35, LOOP 31, ROOMS 34; 54 with
a secret. External `doom_verify` over all 400 stress files:
**400 PASS, 0 FAIL, 0 door-bypassable**: the door is
load-bearing in every level of every family. Per-family
secret rates at seed 20261204: SPINE 54 percent, LOOP 62
percent, ROOMS 53 percent, against a 60 percent attempt roll,
which is the expected shape (a level whose rock offers no
provable dead end simply gets no nook).

**Determinism**: the seed 20261204 stress batch generated
twice; the two SHA-256 file lists are identical.

**Sanitizers**: a 60-level batch (seed 99) under
AddressSanitizer and UndefinedBehaviorSanitizer ran clean
(SPINE 16, LOOP 15, ROOMS 29, 28 secrets).

**In the engine**: headless solve chains cross the families
with zero generator skips: seed 1337 solved 5 (ROOMS, SPINE,
SPINE, ROOMS, ROOMS), seed 424242 solved 10 (all three
families, LOOP at index 8), seed 20261204 solved 8 (four of
them LOOP). Looptest and combattest PASS unchanged. The demo
GIF at the top of the repo README was recaptured from this
build (seed 1337: a ROOMS level, then a SPINE level, 272
frames, two completions, no deaths). Renders of the new
families are in the repo at `docs/p2-loop.png`,
`docs/p2-rooms.png`, and `docs/p2-secret.png`.

Sample hashes (Phase D batch):

- `gen_s1337_i000_11x16.txt` (ROOMS, secret):
  `2b5a006bd2f210158cf75b05d6341fbefef83399a7abe3c7db4189f3902ac462`
- `gen_s1337_i006_14x12.txt` (LOOP):
  `4abe41e7e49b43794fee318b01f5aee54fffdd44efc38d854c4cc4b7403c2e74`
- `gen_s1337_i015_16x12.txt` (LOOP, secret):
  `4060fb0832d904011c1fd86bd7d255b6b27c7685bf0241534fb4e9ae563fd404`

## Playability proof (frames/)

These six frames were rendered from the Phase C seed 1337
batch (the pre-Phase D layouts) and stand as engine renders
of that batch; the Phase D family renders are in the repo at
`docs/p2-loop.png`, `docs/p2-rooms.png`, and
`docs/p2-secret.png`, and the recaptured demo GIF shows the
Phase D batch in motion.

Three generated levels were rendered through the textured
prototype's headless front end (built from `../proto/src/`
into this directory, WAD from the prototype's assets). Two
frames each: one from the start cell facing the door side,
one scripted view of a door, an enemy, or the key. Scripts
are `script_i000.txt`, `script_i002.txt`, `script_i003.txt`
in this directory; bearings were computed from the grids and
the frames were eyeballed against them.

| Frame | Level | What it shows |
|-------|-------|---------------|
| i000_start_to_door | i000, 11x16, STARG1/ZELDOOR/CYBR | From S facing 170 deg toward the door side; the start room, with the cyberdemon sprite visible across it |
| i000_door_closeup | i000 | One cell north of the door, facing south: the ZELDOOR face fills the frame |
| i002_start_to_door | i002, 16x14, STONE2/SPCDOOR1/POSS | From S facing 30 deg toward the door side |
| i002_enemy_view | i002 | From inside the exit region facing north: the zombieman at (6,7), door texture at frame right |
| i003_start_to_door | i003, 16x16, COMPBLUE/ZDOORB1/POSS | From S facing 146 deg toward the door side |
| i003_key_view | i003 | Facing north up column 6: the blue keycard at (6,2) |

Frame hashes (SHA-256, first 16 hex digits):
i000_start_to_door 8b7e3a5700b36bed, i000_door_closeup
afd9247ab941f3cc, i002_start_to_door ca45c68f870aba5b,
i002_enemy_view c28efb61c6db1929, i003_start_to_door
494111b31aebe2de, i003_key_view 67db071fc52f6839.

## Code review (JD's standing order: quality over speed)

The source was re-read end to end as a reviewer after the
build worked, then everything above was re-run. Findings:

1. **Doorstep cells were not protected (correctness, found
   by the smoke test before the formal review).** The first
   build let clutter wall the cell beside the door; the door
   then opened into a wall and the exit region was sealed
   despite both regions being internally connected. Two of
   the first six levels were discarded with EXIT_UNREACHABLE,
   which is how the hole showed itself: the gate caught what
   the construction missed. Fix: `clutter` takes a protected
   doorstep cell per region and never walls it. After the
   fix, 0 discards in the 200-level stress batch.
2. **Loose numeric parsing.** `--seed` used `strtoull` and
   `--count` / `--max-tries` used `atoi`, so junk like
   `--seed abc` silently became seed 0. Fixed with strict
   whole-string parsers; `--size` now also rejects trailing
   junk (`10x16junk` exits 2).
3. **Dead code and a misleading comment** in
   `region_connected` and `gen_attempt` (an unused variable
   each). Removed; the connectivity comment now states why
   the flood fill may roam across the door without weakening
   the per-region check (re-entry is only possible through
   the same door cell, so the in-region visited set is
   exactly the anchor's in-region component).

Checked and found sound, no change:

- **PRNG stream discipline.** Per-level streams derive only
  from (seed, index); retries continue the level's stream;
  size and palette are drawn once per level before attempts,
  so a retry re-rolls layout only.
- **Buffer bounds at 16x16.** All grids and cell lists are
  MAXCELLS (256) entries; each list holds each cell at most
  once; the BFS queue enqueues each cell at most once
  (visited is set at enqueue). The render buffer checks every
  append; the output path is snprintf-checked.
- **`rand_below` never sees 0.** Every call site audited:
  the smallest argument is 2 (orientation); spine placement
  needs W >= 10 for its range of 4, guaranteed by the size
  validation.
- **Palette names** come only from the compile-time tables
  above, each verified in the WAD inventory; nothing is read
  from the environment or the level stream beyond an index
  into those tables.
- **The verifier gate covers the final bytes** (see above),
  and the transpose step cannot smuggle anything past it:
  transposition preserves every checked property, and the
  emitted file is re-verified after transposing regardless.
- **Failure behavior.** Exhausting `--max-tries` aborts the
  batch with the failing verdict named, leaving earlier
  verified levels in place and writing nothing unverified.
  A write error or a post-write verification failure also
  aborts, and the bad file is removed.

## Honest limits

- **One key, one door, one spine.** Phase D added layout
  families and alternate routes inside the start region, but
  every level is still a single key-and-door hunt across one
  spine: no multi-door chains, no second key, and no route
  around the door (the spine forbids one on purpose, in every
  family). Richer dependency structures are Gizmo's P3 lane
  and future work.
- **Architecture is carved, not authored.** ROOMS levels have
  real rooms and corridors now, and LOOP levels a ring and a
  chamber, but room shapes come from a small set of stacking
  rules, and SPINE clutter is still pillars and stubs placed
  by a connectivity rule. Levels read as simple architecture,
  not as hand-designed spaces.
- **The generator guarantees reachability and structure, not
  difficulty or pacing.** Combat, pickups, and opening doors
  exist in the game since Phases A and C; what the generator
  still does not do is tune a level's fight. Enemy counts and
  placements are dressing formulas, and a secret's bonus is
  the only resource the generator places with intent.
- **Counts are formulaic, not tuned**: 2 to 7 enemies and
  1 to 3 health by grid size and stream, never playtested
  for balance.
- **`mkdir` is POSIX.** On Windows the output directory
  should be created beforehand; the generator otherwise only
  needs libc.
- The Glimmer run in `../runs/` was not touched by this
  work, and the ASCII raycaster in `../raycast/` was not
  needed: the textured headless front end built and ran
  without a fight.

## Layout

```
gen/
  GEN.md            this file
  doom_gen.c        the batch command line front end
  genlib.c, genlib.h
                    the generator core (PRNG, construction,
                    verifier logic, palettes), shared with the game
  doom_gen          built binary (Linux x86-64)
  headless          prototype headless renderer, built from ../proto/src/
  batch_run.log     stdout of the deliverable batch run
  script_i000.txt, script_i002.txt, script_i003.txt
                    movement scripts for the frames
  levels/           the 24-level deliverable batch, seed 1337
  frames/           the six playability frames
```
