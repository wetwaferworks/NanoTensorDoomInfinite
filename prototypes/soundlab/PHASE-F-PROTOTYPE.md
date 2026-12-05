# Phase F Prototype: Engine Sound

NanoTensor Doom: Infinite, soundlab, Dec 4, 2026 night.
Status: first prototype, lab only (nothing integrated into the game yet).
All code is our own pure C; no third-party dependencies.

## The headline finding: Freedoom's music is MIDI, not MUS

The plan assumed Freedoom's music lumps would be in id's MUS format,
like the original game's. They are not. Inspecting the bundled
freedoom2.wad (Freedoom 0.13) lump by lump showed:

- 35 music lumps (D_RUNNIN, D_STALKS, ..., D_DM2TTL, D_DM2INT,
  D_READ_M), and every one of them starts with "MThd": they are
  Standard MIDI Files, not MUS. Sizes run from 2,705 bytes
  (D_DM2TTL, the title track) to 83,172 bytes (D_OPENIN).
- One GENMIDI lump, 11,908 bytes: the standard DMX layout
  ("#OPL_II#" magic, 175 records of 36 bytes: 128 melodic patches
  plus 47 percussion) with Freedoom's appended table of 175
  32-byte ASCII instrument names. Verified byte by byte against
  the Doom Wiki's GENMIDI documentation; the voice layout splits
  each operator's fields (key-scale level and output level are
  separate bytes, feedback/connection share a byte, and bytes
  14..15 of each voice are a signed base note offset in semitones).

So the soundlab grew two parsers feeding one event representation:

- `src/midi.c`: a Standard MIDI File parser (formats 0 and 1,
  running status, tempo meta events, SysEx skipping, SMPTE
  divisions). This is the path Freedoom's tracks take today.
- `src/mus.c`: a MUS parser built to the published MUS spec
  (140 ticks/sec, channel 15 percussion, controller 0 as program
  change, the MUS controller map, last-volume reuse, multi-byte
  delays). No MUS lump exists in the Freedoom WAD to test it
  against, so it is validated by `src/mustest.c` against a
  hand-built MUS byte stream with known contents: all 12 checks
  pass. This parser is the road for a future user-supplied
  DOOM2.WAD, whose music lumps are MUS.

## The synth: `src/opl.c`

A two-operator FM synth in the spirit of the OPL2/AdLib chip the
original game shipped with, driven entirely by the WAD's own
GENMIDI bank (all 175 patches; no hand-mapped subset was needed).
Per GENMIDI voice: modulator and carrier operators with the OPL2
waveform set (sine, half-sine, abs-sine, quarter-sine; the chip's
2-bit select, so stored values are masked to 0..3), ADSR envelopes
from the patch rates, output level (0.75 dB steps) and key-scale
level, modulator self-feedback, and FM or additive connection.
Double-voice patches (flag 0x0004) spawn a second voice detuned by
the record's fine-tuning byte; fixed-pitch patches play at their
fixed note. Percussion (MIDI channel 9, MUS channel 15) maps to
bank entries 128..174. Pitch bend, channel volume, expression,
pan, and the sustain pedal are honored; up to 96 simultaneous
voices with quietest-first stealing; the mix runs through a tanh
soft clip into 16-bit stereo PCM.

Envelope timings use smooth exponential curves fitted to the
chip's rate behavior, and key-scale attenuation is a simple
per-octave approximation: musical, not cycle-accurate.

## The render: D_RUNNIN, Freedoom's MAP01 track

- Parsed: 8,762 events, 3,099 score note-ons over 15,360 ticks.
  Channels used: 0, 1, 2, 3, 5, 6, 8, 9 (percussion, 932 notes),
  10. Programs used: 0 Acoustic Grand Piano, 18 Rock Organ,
  29 Overdriven Guitar, 30 Distortion Guitar, 34 Electric Bass
  (pick), 80 Lead 1 (square), 81 Lead 2 (sawtooth). The 3,099
  score notes spawn 5,771 synth voices (double-voice patches).
- Output: 85.48 seconds, 44,100 Hz stereo 16-bit WAV,
  3,769,590 frames. Pre-clip peak 1.795, output RMS about
  -8 dBFS, peak voices 96 (the cap, reached in the densest
  passages; stealing is graceful but real).
- Deterministic: rendered twice, identical bytes both times.
  SHA-256: 507d9b99f1931c8bd7a4a9a1a79c9a8f596c63fff0b33597aad2c4956ffdd5c9
- Render cost on this shared bench (1.5 vCPU): about 17 s of CPU
  for 85 s of audio.
- Deliverable: `DoomSound-Freedoom-Track.wav` in your_files.

## The player: DoomSound-Proto.exe

A minimal Win32 front end: loads a WAD (default freedoom2.wad
beside the exe), renders the chosen lump (default D_RUNNIN) with
the same synth, and loops it through waveOut until Esc or close.
Cross-built with the bench's win32-thread-model MinGW (per the
flavor rule); its imports are exactly KERNEL32, USER32, WINMM and
msvcrt, with no MinGW runtime DLLs to ship, and the linker resolved
every import against those system libraries. WINMM is a Windows
system DLL, the audio peer of GDI32 in the platform layer.
Honest limit: the exe was not run on this bench (the bench Wine
prefix is broken, per the fix round's note, and there is no audio
device here); its first real run is on JD's PC. The WAV above is
the same render code producing the same bytes the exe will play.

## Honest limits

- Envelope and KSL curves are approximations of the chip, not
  Nuked-OPL3-grade emulation. Vibrato and tremolo LFOs (the AM/VIB
  bits) are parsed but not yet applied.
- 96-voice cap with stealing; the densest passages of D_RUNNIN
  reach it.
- No sound effects yet (that is the DMX digitized/SFX side, a
  separate lump family), no mixing of music with game audio, no
  in-game integration: the renderer is offline/pre-render today.
- The MUS parser is spec-built and unit-tested but has not yet
  met a real MUS lump; that happens the day a DOOM2.WAD arrives.

## Integration plan

1. A sound module behind the front-end seam: the game asks for a
   track by lump name; the module owns parser, bank and synth.
2. Streaming voices instead of a full pre-render, so level
   changes can crossfade tracks and SFX can mix in.
3. Per-level track selection (the level generator picks a D_*
   lump per level from the WAD in use), with Freedoom's tracks as
   the shipped default.
4. BYO-WAD music: when the user's own DOOM2.WAD sits beside the
   exe (the fix round's loader), its MUS lumps and its GENMIDI
   bank flow through exactly these parsers. Bobby Prince's music
   is only ever played from a WAD the user supplies; nothing
   copyrighted is created or shipped by us.

## Files

- `src/wad.c`, `src/wad.h`: copied read-only from the game proto
  (never written back).
- `src/song.h`, `src/song.c`: common event representation.
- `src/mus.c`, `src/midi.c`: the two parsers.
- `src/genmidi.h`, `src/genmidi.c`: bank parser plus a small
  built-in fallback bank for WADs without GENMIDI.
- `src/opl.h`, `src/opl.c`: the synth and renderer.
- `src/musrender.c`: CLI (info + render to WAV).
- `src/mustest.c`: MUS parser unit test (12/12 pass).
- `src/winmain.c`: DoomSound-Proto.exe.
- `src/wadls.c`, `src/waddump.c`, `src/gmstat.c`: inspection
  tools used to establish the findings above.
- `build.sh`: builds everything.
