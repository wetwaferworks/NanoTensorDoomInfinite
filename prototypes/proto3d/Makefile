# Phase E 3D prototype. Two builds from the same renderer:
#   headless  - native, renders scripted proof frames + timing
#   win32     - cross-built playable prototype (Doom3D-Proto.exe)
CC      = gcc
MC      = x86_64-w64-mingw32-gcc
CFLAGS  = -O2 -std=gnu99 -Wall -Wextra -Isrc
CORE    = src/wad.c src/level.c src/img.c src/pngw.c src/render3d.c

all: headless win32

headless: $(CORE) src/headless_main.c
	$(CC) $(CFLAGS) -o $@ $(CORE) src/headless_main.c -lm

win32: Doom3D-Proto.exe
Doom3D-Proto.exe: $(CORE) src/win32_main.c
	$(MC) $(CFLAGS) -o $@ $(CORE) src/win32_main.c -lgdi32 -luser32 -lkernel32 -lm -static-libgcc

clean:
	rm -f headless Doom3D-Proto.exe

.PHONY: all clean win32
