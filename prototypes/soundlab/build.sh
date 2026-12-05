#!/bin/sh
# Soundlab build: native tools + the Win32 playback prototype.
# Pure C99, no third-party dependencies.
set -e
cd "$(dirname "$0")"
export TMPDIR="${TMPDIR:-$PWD/tmp}"
mkdir -p "$TMPDIR"
CC=${CC:-gcc}
CFLAGS="-O2 -Wall -Wextra -std=c99"
CORE="src/wad.c src/song.c src/mus.c src/midi.c src/genmidi.c src/opl.c"

$CC $CFLAGS -o wadls     src/wadls.c src/wad.c
$CC $CFLAGS -o waddump   src/waddump.c src/wad.c
$CC $CFLAGS -o gmstat    src/gmstat.c src/wad.c
$CC $CFLAGS -o mustest   src/mustest.c src/mus.c src/song.c
$CC $CFLAGS -o musrender src/musrender.c $CORE -lm

MINGW=${MINGW:-x86_64-w64-mingw32-gcc}
$MINGW $CFLAGS -DSOUNDLAB_NO_MAIN -o DoomSound-Proto.exe \
    src/winmain.c src/musrender.c $CORE -lwinmm -lm
echo "built: wadls waddump gmstat mustest musrender DoomSound-Proto.exe"
