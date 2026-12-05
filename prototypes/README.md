# Prototypes

First prototypes for the two roads beyond the shipped 2.5D
engine, built and proven in the lab on December 4, 2026.
Each lives in its own folder with its full lab notes.
Binaries, rendered audio, and proof frames stay out of the
repo; this is source and documentation only.

## proto3d: Phase E, a true 3D renderer

The grid levels become real geometry: one textured quad per
exposed wall face, textured floor and ceiling planes, a
per-pixel depth buffer, perspective-correct texturing, and a
camera with true pitch (freelook), which the DDA raycaster
cannot do. Enemies and pickups render as depth-tested
billboards. A deterministic scripted camera renders proof
frames that come out byte-identical across runs, and the
playable Win32 prototype holds 54 fps at 640x480 on the
shared bench VM. Details: `proto3d/PHASE-E-PROTOTYPE.md`.

Status: proven in the lab. Integration into the main game
(the E2 step, behind the existing renderer seam) is in
progress in the main tree.

Honest limits: one floor and ceiling height (the grid format
carries no height data), cylindrical billboards, and no
gameplay yet: no shooting, doors, or level chaining in the
prototype itself.

## soundlab: Phase F, engine sound

The engine's first sound, all our own pure C. Freedoom's 35
music lumps turned out to be Standard MIDI Files, not id's
MUS format, so the lab carries two parsers feeding one event
representation: a Standard MIDI parser for Freedoom's tracks,
and a spec-built MUS parser (validated 12 of 12 checks
against a hand-built MUS stream) ready for a user-supplied
DOOM2.WAD. A two-operator FM synth in the OPL2 spirit plays
the WAD's own GENMIDI bank, all 175 patches, and renders
Freedoom's D_RUNNIN to a 44.1 kHz stereo WAV that hashes
identically across renders. Details:
`soundlab/PHASE-F-PROTOTYPE.md`.

Status: proven in the lab. Nothing is integrated into the
game yet; integration puts the synth behind the front-end
seam with per-level track selection, and music from a
player's own DOOM2.WAD runs through these same parsers.
Nothing copyrighted is shipped: the code only plays music
from a WAD the player supplies.

Honest limits: envelope and key-scale curves are musical
approximations, not cycle-accurate chip emulation; the
densest passages reach the 96-voice cap; no sound effects
yet; the MUS parser has not yet met a real MUS lump; the
prototype player exe has not run on the bench (no audio
device, Wine prefix down), so the rendered WAV is the proof.
