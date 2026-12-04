# NanoTensor Doom: Infinite, First Exploration

Date: 2026-12-04. Lab: `~/workspace/nanotensor/doom-lab/`. Repo untouched.
Concept and design constraint: JD (Dec 3, 2026). Exploration run at JD's
direction (Dec 4, 2026): see whether Muse Glimmer, through the existing
NTSE forward engine and the U4 pack, can emit Doom-like levels zero-shot,
in a text encoding a program can verify. JD's standing constraint governs
the whole design: generated levels must have STRUCTURE... keys, locked
doors, and completions (exits). Pipeline: generate, deterministically
verify solvability, then play.

Zero-shot only. No training was done or attempted; JD plans to run a
training session on Doom information himself. The honest prior, stated
before any results: prompting alone probably does not get there, and a
zero-shot failure is a valuable result.

## 1. Level encoding

A level is a rectangular ASCII grid, 10 rows x 10 columns, one character
per cell, rows separated by newlines. One line of legend defines it:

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

Why this shape:

- Single ASCII characters, no multi-character tokens to misalign, and a
  strict parser can reject anything else.
- Runs of `#` and `.` merge heavily under Glimmer's BPE tokenizer, so a
  full 10x10 level costs very little generation budget: the two
  hand-made reference levels tokenize to 52 and 37 tokens (measured with
  the engine's own tokenizer, BOS excluded). That matters on this bench,
  where one decode step costs about 208 s (see section 3).
- Solvability semantics are deliberately simple and Doom-like: 4-way
  movement, one key type opens every locked door, enemies and health do
  not block completion.

Hand-made valid reference level (`level_valid_1.txt`, verifier PASS):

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
second, differently shaped valid level (`level_valid_2.txt`, horizontal
wall row, door at the right end) also passes and serves as the example
in probe prompt 2.

## 2. Deterministic verifier

`doom_verify.c` (pure C, libc only; build: `cc -O2 -std=gnu11`).
It reads a file, extracts the first maximal run of at least 4
equal-length symbol-only rows (so it can grade raw model output with
prose around the grid), then checks:

- Structure: exactly one `S`, exactly one `X`, at least one `K`, at
  least one `D`. Named failures: PARSE_NO_GRID, NO_START, MULTI_START,
  NO_EXIT, MULTI_EXIT, NO_KEY, NO_DOOR.
- Solvability, two-phase BFS from `S`:
  - Phase 1, doors treated as walls: some key must be reachable,
    else FAIL KEY_LOCKED_AWAY.
  - Phase 2, doors treated as floor (key in hand): the exit must be
    reachable, else FAIL EXIT_UNREACHABLE.
  - If the exit is also reachable in phase 1, the verifier still passes
    the level but prints a note that the door is not load-bearing
    (the lock can be bypassed on foot).

Verifier self-tests, run 2026-12-04, all correct:

| Input | Expected | Got |
|-------|----------|-----|
| level_valid_1.txt | PASS | PASS |
| level_valid_2.txt | PASS | PASS |
| level_broken_nokey.txt (K removed) | FAIL NO_KEY | FAIL NO_KEY |
| level_broken_keybehind.txt (only key on the exit side of the door) | FAIL KEY_LOCKED_AWAY | FAIL KEY_LOCKED_AWAY |
| level_broken_exitwalled.txt (exit sealed in walls) | FAIL EXIT_UNREACHABLE | FAIL EXIT_UNREACHABLE |

## 3. Zero-shot probe design

Engine: the existing `nq2_glimmer_infer` (binary in
`~/workspace/nanotensor/glimmer-engine-run/`, source in the repo at
`main/tools/nq2_glimmer_infer.c`), run in raw completion mode (no chat
template; the encoder prepends BOS). Pack: `glimmer30b-u4.nq2`
(SHA-256 on file in the pack manifest). Greedy decoding, 4 threads,
generation cap 90 tokens (about 1.7x the denser reference level's 52
tokens; enough for a full grid plus trailing slack, small enough to
bound the run).

Bench physics, measured: one weight sweep streams the 14 GB pack from
disk (RAM is about 8 GB, so the pack cannot stay cached). Prefill of
prompt 1 (152 positions) took 1498.0 s, about 9.9 s per position.
Decode costs about 208 s per token (measured on the Dec 3-4 greeting
run: 16 tokens in about 61 minutes including prefill). A single sample
is therefore a run of roughly 3 to 6 hours: about 25 minutes of
prefill, then 40 to 90 decode steps.

Execution history, stated plainly because it bounds what this round can
claim: the probe driver (`run_probe.sh`, detached, sequential) was
launched three times on 2026-12-04. The first launch (15:36 UTC)
completed sample 1's prefill and entered generation, but this bench's
runtime terminated the detached engine process before generation
finished, and the engine prints generated text only at the end of a
run, so no partial output survived. The second launch (16:07 UTC) was
terminated the same way during prefill. The third launch (16:17 UTC)
hardened the driver with in-driver retries (up to 3 attempts per
sample, stopping when a log contains generated text) and was left
running; its logs land in `runs/` (`sample1.log`, `sample2.log`,
`driver.log`, `*.done` flags on completion). Collection procedure for
whoever picks this up: run `extract_gen.py` on a finished sample log
to get the raw generation, then `doom_verify` on the raw file.

Two prompts, differing in wording and in which reference level they
show, so greedy decoding produces two distinct shots:

- Sample 1: `prompt1.txt`, 152 tokens. Compact legend, explicit rules
  (key reachable without crossing D; exit reachable through D after the
  key), example = valid level 1, ends with "New level:".
- Sample 2: `prompt2.txt`, 131 tokens. Different phrasing of the same
  contract, example = valid level 2, ends with "Another level:".

U8 was not run: at roughly 2x the U4 pack size its sweep cost doubles,
and the time budget did not honestly allow it. That is a gap in this
exploration, recorded as such.

## 4. Per-sample verdicts

No completed generation exists yet, for the infrastructure reason
documented in section 3. Verdict table, as of this memo:

| Sample | Prompt tokens | Status | Verifier verdict |
|--------|---------------|--------|------------------|
| 1 (prompt1, U4, greedy, cap 90) | 152 | Prefill completed on launch 1 (1498.0 s); generation killed by runtime cleanup. Relaunched 16:17 UTC with retries; in progress. | none yet |
| 2 (prompt2, U4, greedy, cap 90) | 131 | Queued behind sample 1 in the driver. | none yet |

One piece of genuine zero-shot evidence did survive launch 1: the
next-token distribution immediately after prompt 1. The prompt ends
with "New level:" and the in-context example begins directly with a
row of `#`. The model's top 5 for the first generated token was:

| Token | p |
|-------|---|
| `" \n"` | 0.132 |
| `" ("` | 0.110 |
| `" "` | 0.103 |
| `" replace"` | 0.054 |
| `" a"` | 0.037 |

No grid fragment appears in the top 5, and the distribution is diffuse
(top candidate at 13%). One token is weak evidence, and it is reported
as exactly that: at the exact point where a format-locked model would
commit to a wall row, the U4 raw-completion model did not. This is
consistent with the prior that the format contract has to be trained
in, and it is not, by itself, proof that a full generation would have
failed.

## 5. Failure taxonomy

Classes defined for grading samples (a sample can carry several):

- PARSE: no extractable grid in the output (prose, code, repetition of
  the prompt, or symbol soup with no rectangular block).
- STRUCTURE: a grid exists but fails a count check (verifier reasons
  NO_START, MULTI_START, NO_EXIT, MULTI_EXIT, NO_KEY, NO_DOOR), or
  rows of unequal length.
- SOLVABILITY: structure passes but BFS fails (KEY_LOCKED_AWAY,
  EXIT_UNREACHABLE), or the level passes with the verifier's
  door-not-load-bearing note (a soft structural failure: the lock is
  decoration).
- ECHO: the output reproduces the prompt's example level instead of
  generating a new one (checked by direct comparison).
- INFRA: no output at all because the run was killed. Both attempted
  samples so far are INFRA, which is a property of this bench's
  runtime, not of the model. Keeping INFRA in the taxonomy matters:
  without it, killed runs would silently masquerade as model failures.

## 6. Feasibility: what a Doom mode for Glimmer would need

Bottom line first: nothing in this round contradicts JD's plan, and
the one piece of model evidence gathered points the way the prior
said it would. Zero-shot, the format is not locked in (section 4);
the contract will very likely have to be trained. The good news is
that the training target is unusually well defined, because the
verifier turns "a good level" into a decidable property.

Training data shape that matches the encoding:

- The unit of training data should be the exact artifact the pipeline
  consumes: prompt-shaped text ending in a complete encoded level,
  where every level in the corpus has been run through `doom_verify`
  and passed. A generator-side level fuzzer can manufacture unlimited
  verified levels: random room layouts and wall spines, door
  placement, key placement constrained to the start side, exit on the
  far side, BFS-checked before admission. Structure (key before door,
  exit behind door) is then a property of every example, not a hope.
- Include near-miss negatives only if the training method can use
  them (preference pairs: a PASS level over a FAIL level differing by
  one cell). For plain supervised fine-tuning: positives only, all
  verified.
- Hold the legend text identical between training and inference
  prompts, so the mode is a learned behavior rather than a fresh
  puzzle each session.
- Vary grid size (8x8 up to 14x14 and beyond), symbol mix, and door
  counts only after the single-key contract is solid; add multi-key
  chains later.

What the zero-shot evidence says about prompting alone: with a tight
prompt, one worked example, and greedy decoding, the model did not
commit to the grid format at the first generated token (section 4).
Prompting may still get further than that single distribution
suggests; the completed samples, when collected from `runs/`, are the
real test. But nobody should budget for a prompt-only Doom mode on
this evidence.

What remains unknown:

- Whether U8 or bf16 zero-shot does materially better. Untested here;
  U8's sweep cost is roughly double U4's and the time budget did not
  honestly allow it.
- Sampled (non-greedy) decoding. Greedy was the deterministic choice
  for a first probe; level generation might benefit from temperature.
- Whether fine-tuning on verified levels teaches the solvability
  constraint itself or only the surface format. The verifier makes
  this measurable: pass rate on held-out prompts, before and after.
- Larger levels (14x14 and up) and multi-door chains: untested.
- Playability beyond solvability: enemy placement, pacing, and fun
  are outside the verifier's scope. That is JD's third step (generate,
  verify, then play), and it needs a player, human or scripted, in
  the loop.

## Files in this lab

- `Doom-Infinite-Exploration-2026-12-04.md` (this memo)
- `doom_verify.c`, `doom_verify` (verifier source and binary)
- `level_valid_1.txt`, `level_valid_2.txt` (hand-made valid levels)
- `level_broken_nokey.txt`, `level_broken_keybehind.txt`,
  `level_broken_exitwalled.txt` (verifier self-test fixtures)
- `prompt1.txt`, `prompt2.txt` (probe prompts, verbatim)
- `run_probe.sh` (detached driver), `extract_gen.py` (log extractor,
  tooling)
- `runs/` (raw engine logs, extracted generations, verifier output)

## Collection addendum (Elfie, 2026-12-04 ~3:00 PM EST)

Sample 1 COMPLETED (driver exit=0, ended 2026-12-04T17:49:29Z; prefill 1521.7 s). Generated text, verbatim: " \n##########\n#S..#....#\n#..#.#..E#\n#.." then "[sequence full]" (token cap). Classification: MODEL output, INCOMPLETE. The fragment is format-correct (full wall border row, S at top-left interior, interior wall segments, an E placed) and matches NEITHER fixture verbatim (valid_1 row 2 is #S...#...#; valid_2 is #S.......#; her rows do not appear in prompt1.txt). Zero-shot, she began producing the format unprompted by any copy. Not verifier-runnable: 3.5 of 10 rows. Sample 2: started 17:49:29Z, prompt loaded (131 tokens), produced NO generation, left no completion record, process gone. Classification: INFRA, no result. Probe is now fully stopped; both samples accounted for.
