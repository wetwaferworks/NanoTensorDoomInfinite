# NanoTensor Doom: Infinite, playable textured prototype.
# Pure C (libc + libm only for wadtool and headless; SDL2 for doom_sdl).

CC      ?= cc
CFLAGS  ?= -O2 -std=gnu11 -Wall -Wextra
LDLIBS   = -lm

CORE = src/wad.c src/level.c src/engine.c src/game.c src/img.c src/pngw.c ../gen/genlib.c
GENINC = -I../gen

SDL_CFLAGS := $(shell pkg-config --cflags sdl2 2>/dev/null)
SDL_LIBS   := $(shell pkg-config --libs sdl2 2>/dev/null)
ifeq ($(SDL_CFLAGS),)
ifneq ($(wildcard /usr/include/SDL2/SDL.h),)
SDL_CFLAGS = -I/usr/include/SDL2
SDL_LIBS = -lSDL2
endif
endif

all: wadtool headless doom_sdl

wadtool: src/wadtool.c src/wad.c src/img.c src/pngw.c
	$(CC) $(CFLAGS) -o $@ src/wadtool.c src/wad.c src/img.c src/pngw.c $(LDLIBS)

headless: src/headless.c $(CORE)
	$(CC) $(CFLAGS) $(GENINC) -o $@ src/headless.c $(CORE) $(LDLIBS)

doom_sdl: src/sdl_main.c $(CORE) src/pngw.c
ifeq ($(SDL_LIBS),)
	@echo "SDL2 development files not found: skipping doom_sdl."
	@echo "Install libsdl2-dev (Linux) or the SDL2 mingw SDK (Windows) to build it."
else
	$(CC) $(CFLAGS) $(GENINC) $(SDL_CFLAGS) -o $@ src/sdl_main.c src/wad.c src/level.c src/engine.c src/game.c src/img.c src/pngw.c ../gen/genlib.c $(SDL_LIBS) $(LDLIBS)
endif

frames: headless
	./headless assets/freedoom2.wad levels/level1.txt levels/walk1.txt frames
	./headless assets/freedoom2.wad levels/level1.txt levels/sprites1.txt frames
	./headless assets/freedoom2.wad levels/level2.txt levels/walk2.txt frames

clean:
	rm -f wadtool headless doom_sdl

.PHONY: all frames clean
