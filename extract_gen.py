#!/usr/bin/env python3
"""Extract the engine's 'generated text' payload from a run log into a
raw .txt file for the verifier. Tooling only (not runtime code).
Usage: extract_gen.py sampleN.log sampleN.raw.txt"""
import sys

src, dst = sys.argv[1], sys.argv[2]
data = open(src, encoding="utf-8", errors="replace").read()
marker = 'generated text: "'
i = data.find(marker)
if i < 0:
    print("no generated text found (run still in progress?)")
    sys.exit(1)
rest = data[i + len(marker):]
# the payload ends at the closing quote that terminates the printf line
j = rest.rfind('"\n')
payload = rest[:j] if j >= 0 else rest
open(dst, "w", encoding="utf-8").write(payload + "\n")
print(f"wrote {len(payload)} chars to {dst}")
print("---- payload ----")
print(payload)
print("-----------------")
