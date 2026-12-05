# Level Encoding Specification

NanoTensor Doom: Infinite, text level format, version of 2026-12-04.
This is the format contract shared by the generator (a language model),
the deterministic verifier (`doom_verify.c`), and any future training
data. Hold the legend text identical between training and inference
prompts, so the mode is a learned behavior rather than a fresh puzzle
each session.

## Format

A level is a rectangular ASCII grid, 10 rows x 10 columns, one
character per cell, rows separated by newlines. The verifier accepts
any rectangular grid of at least 4 rows with equal row lengths (up to
64 x 64), so larger grids can be introduced later without a format
change; 10 x 10 is the current contract.

## Symbols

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
| `*` | secret nook floor (optional; plain passable floor that the generator carved as a hidden dead-end pocket, Phase D; the pickup inside a nook uses the usual `H` / `A` / `R` symbols) |

## Solvability semantics

Deliberately simple and Doom-like:

- Movement is 4-way (up, down, left, right).
- One key type opens every locked door.
- Enemies, health, ammo and armor do not block completion: a level
  is completable with enemies alive and pickups uncollected. In the
  game, `A` restores pistol ammo and `R` grants armor; both are
  dressings as far as solvability is concerned, exactly like `H`.
- A level is solvable when (a) some key is reachable from `S` without
  crossing a `D`, and (b) the exit is reachable from `S` once doors
  count as passable. This is exactly what `doom_verify.c` checks, in
  two BFS phases.
- Secret nooks (`*`) are never part of the solvability contract: a
  nook is a bonus dead end holding one pickup, reachable on foot but
  required for nothing. Verifiers treat `*` as ordinary floor, and a
  level with its nook cells replaced by `#` must still verify.

## Why this shape

- Single ASCII characters, no multi-character tokens to misalign, and
  a strict parser can reject anything else.
- Runs of `#` and `.` merge heavily under the Glimmer BPE tokenizer,
  so a full 10 x 10 level is cheap to generate: the two hand-made
  reference levels in this repo tokenize to 52 and 37 tokens (measured
  with the NTSE engine's own tokenizer, BOS excluded).

## Reference level

`level_valid_1.txt` (verifier PASS):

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

The wall column at x=5 makes the locked door the only way from the
start side to the exit side, and the key sits on the start side. A
second, differently shaped valid level, `level_valid_2.txt`
(horizontal wall row, door at the right end), also passes.

## Verifier failure reasons

Structure failures: PARSE_NO_GRID, NO_START, MULTI_START, NO_EXIT,
MULTI_EXIT, NO_KEY, NO_DOOR. Solvability failures: KEY_LOCKED_AWAY,
EXIT_UNREACHABLE. A level can also PASS with a printed note that the
exit is reachable without the key, meaning the door is not
load-bearing (the lock can be bypassed on foot).
