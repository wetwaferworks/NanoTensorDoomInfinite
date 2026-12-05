# NanoTensor Doom: Infinite, playable textured prototype.
# Pure C. No third-party libraries anywhere: wadtool and
# headless need only libc and libm; the interactive front ends
# use OS-native APIs only (Win32 on Windows, Xlib on Linux).

CC      ?= cc
CFLAGS  ?= -O2 -std=gnu11 -Wall -Wextra
LDLIBS   = -lm

CORE = src/wad.c src/level.c src/engine.c src/render3d.c src/game.c src/img.c src/pngw.c src/input.c src/audio.c src/song.c src/midi.c src/mus.c src/genmidi.c src/opl.c src/menu.c src/hud.c ../gen/genlib.c
FRONT = src/wad.c src/level.c src/engine.c src/render3d.c src/game.c src/img.c src/hud.c src/input.c src/audio.c src/song.c src/midi.c src/mus.c src/genmidi.c src/opl.c src/settings.c src/menu.c ../gen/genlib.c
GENINC = -I../gen

# X11 front end, when the OS-shipped Xlib headers are present.
X11_LIBS :=
ifneq ($(wildcard /usr/include/X11/Xlib.h),)
X11_LIBS = -lX11
endif

# MinGW cross compiler for the Windows build (win32 thread
# model flavor, per the project's toolchain notes): looked up
# on PATH first, then in the bench toolroot.
MINGW := $(shell for d in "" "$$HOME/winetest/toolroot/usr/bin/"; do \
	if [ -x "$${d}x86_64-w64-mingw32-gcc-win32" ]; then \
		echo "$${d}x86_64-w64-mingw32-gcc-win32"; break; fi; done)

all: wadtool headless doom_x11 doom_win.exe

wadtool: src/wadtool.c src/wad.c src/img.c src/pngw.c
	$(CC) $(CFLAGS) -o $@ src/wadtool.c src/wad.c src/img.c src/pngw.c $(LDLIBS)

headless: src/headless.c $(CORE)
	$(CC) $(CFLAGS) $(GENINC) -o $@ src/headless.c $(CORE) $(LDLIBS) -lpthread

doom_x11: src/x11_main.c $(FRONT)
ifeq ($(X11_LIBS),)
	@echo "X11 headers not found: skipping doom_x11."
else
	$(CC) $(CFLAGS) $(GENINC) -o $@ src/x11_main.c $(FRONT) $(X11_LIBS) $(LDLIBS)
endif

# The Windows exe: Win32 API only (kernel32, user32, gdi32,
# winmm for the audio output), libgcc linked statically so
# the exe carries no runtime DLL of its own and imports only
# operating system DLLs.
doom_win.exe: src/win32_main.c $(FRONT)
ifeq ($(MINGW),)
	@echo "MinGW cross compiler not found: skipping doom_win.exe."
	@echo "Any MinGW gcc targeting Windows can build src/win32_main.c directly."
else
	$(MINGW) -O2 -std=gnu11 -Wall -Wextra $(GENINC) -o $@ src/win32_main.c $(FRONT) -lgdi32 -luser32 -lwinmm -static-libgcc $(LDLIBS)
endif

frames: headless
	./headless assets/freedoom2.wad levels/level1.txt levels/walk1.txt frames
	./headless assets/freedoom2.wad levels/level1.txt levels/sprites1.txt frames
	./headless assets/freedoom2.wad levels/level2.txt levels/walk2.txt frames

clean:
	rm -f wadtool headless doom_x11 doom_win.exe

.PHONY: all frames clean
