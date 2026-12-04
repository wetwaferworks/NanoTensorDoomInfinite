# NanoTensor Doom: Infinite

A language model generating Doom-like levels endlessly, where every
generated level is deterministically verified solvable before it is
allowed to count: each level must have structure, a key, a locked
door that needs the key, and an exit behind the door. The pipeline is
three steps: generate, deterministically verify solvability, then
play. The generator under test is Muse Glimmer, packed and run by
NanoTensor; the verifier is a small pure C program that settles the
solvability question by breadth-first search, not by opinion.

## Status

Early exploration, December 4, 2026. The level encoding and the
verifier are built and tested. The first zero-shot generation probe
(prompting only, no training) is in progress; see "Findings so far"
below and the exploration memo for the full record. No training has
been done yet. Fine-tuning the model on verified levels is planned,
and the verifier makes that training target decidable: a level fuzzer
can manufacture unlimited levels that pass by construction, so
structure becomes a property of every training example.

## Dependency

This project depends on **NanoTensorStreamEngine-o2 (NTSE-o2)** for
the `.nq2` model packs and the Glimmer forward engine
(`nq2_glimmer_infer`):

https://github.com/wetwaferworks/NanoTensorStreamEngine-o2

Nothing in this repo replaces or vendors that engine; the probe
driver calls it as an external binary.

## Contents

- `ENCODING.md`: the text level format specification (symbols,
  solvability semantics, reference level).
- `Doom-Infinite-Exploration-2026-12-04.md`: the first exploration
  memo, with probe design, execution history, verdicts, failure
  taxonomy, and feasibility analysis.
- `doom_verify.c`: the deterministic verifier. Pure C, libc only.
- `level_valid_1.txt`, `level_valid_2.txt`: hand-made valid levels,
  used as verifier fixtures and as prompt examples.
- `level_broken_nokey.txt`, `level_broken_keybehind.txt`,
  `level_broken_exitwalled.txt`: verifier self-test fixtures, one per
  solvability failure mode.
- `prompt1.txt`, `prompt2.txt`: the two zero-shot probe prompts,
  verbatim.
- `run_probe.sh`: the probe driver. It runs the two samples
  sequentially against the NTSE engine and the U4 pack, greedy
  decoding, 90 token cap, with retries. Paths inside it point at the
  originating lab and will need adjusting anywhere else.
- `extract_gen.py`: tooling that extracts the engine's generated text
  from a run log into a raw file for the verifier. Tooling only, not
  runtime code.
- `RUNS.md`: where generation run outputs live (not in this repo) and
  how to collect and grade a finished run.
- `LICENSE`: MIT.

## Build and test the verifier

```
cc -O2 -std=gnu11 -o doom_verify doom_verify.c
```

Self-tests, using the shipped fixtures:

```
./doom_verify level_valid_1.txt            # PASS
./doom_verify level_valid_2.txt            # PASS
./doom_verify level_broken_nokey.txt       # FAIL NO_KEY
./doom_verify level_broken_keybehind.txt   # FAIL KEY_LOCKED_AWAY
./doom_verify level_broken_exitwalled.txt  # FAIL EXIT_UNREACHABLE
```

All five behaved exactly as expected on 2026-12-04.

## Findings so far

- A full 10 x 10 level costs only **37 to 52 tokens** to generate:
  runs of wall and floor characters merge heavily under Glimmer's
  BPE tokenizer (measured with the engine's own tokenizer).
- The verifier is exact on its self-tests: both valid fixtures pass,
  and each broken fixture fails with the correct named reason.
- The generation probe is slow going on the originating bench, for
  infrastructure reasons, not model reasons: the 14 GB U4 pack
  streams from disk every sweep, decode costs about 208 seconds per
  token, and a single sample is a 3 to 6 hour run. This bench's
  runtime terminated the first two detached launches before any
  output survived; a third, hardened launch was still running when
  this package was assembled. No completed generation exists yet.
- The one piece of zero-shot evidence in hand: the next-token
  distribution immediately after prompt 1 was diffuse (top candidate
  at 13 percent, no grid fragment in the top 5), at exactly the point
  where a format-locked model would commit to a wall row. Weak
  evidence, reported as such in the memo. It leans the way the prior
  said: the format contract will very likely have to be trained in,
  which is the planned next step.
- U8 was not probed: its sweep cost is roughly double U4's and the
  time budget did not honestly allow it. Recorded as a gap in the
  memo.

## Credits

Concept and design constraint (structure: keys, locked doors, exits)
by JD, Wet Wafer Works. Lab implementation and exploration by Elfie
(Muse Wonder).

## License

MIT. See `LICENSE`.
