# Generation Runs

Run outputs are NOT kept in this repository. They live in the lab
where the probe runs:

```
~/workspace/nanotensor/doom-lab/runs/
```

Expected files there:

- `sample1.log`, `sample2.log`: raw engine logs, one per probe sample.
- `sample1.err`, `sample2.err`: engine stderr for each sample.
- `driver.log`: the probe driver log (`run_probe.sh`), with start,
  exit, and retry lines per attempt.
- `sample1.done`, `sample2.done`, `all.done`: completion flags the
  driver touches when a sample (or the whole probe) finishes.

## Collection procedure

From the exploration memo (Doom-Infinite-Exploration-2026-12-04.md,
section 3), for whoever picks up a finished run:

1. Confirm the sample actually finished: its `.done` flag exists and
   the sample log contains the engine's generated text.
2. Extract the raw generation from the log:

   ```
   python3 extract_gen.py runs/sample1.log sample1.raw.txt
   ```

   (`extract_gen.py` is tooling, not runtime code.)
3. Grade the raw generation with the verifier:

   ```
   ./doom_verify sample1.raw.txt
   ```
4. Record the verdict in the memo's section 4 table, using the
   failure taxonomy in section 5 (PARSE, STRUCTURE, SOLVABILITY,
   ECHO, INFRA). INFRA means the run was killed before producing
   output; it is a property of the bench, not of the model, and must
   never be recorded as a model failure.

## Status at packaging time (2026-12-04)

The probe's third launch (16:17 UTC, driver hardened with in-driver
retries after this bench's runtime terminated the first two detached
launches) was still in progress when this package was assembled. No
completed generation existed yet. See the memo, sections 3 and 4, for
the full execution history and the one piece of surviving zero-shot
evidence (the first-token distribution after prompt 1).
