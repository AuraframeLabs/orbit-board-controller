CC ?= cc
CFLAGS ?= -O2
SDL_LIBS ?= -lSDL2 -lm

orbit_controller: controller.c sdl_interface.h glyphs.h ../source/protocol.h ../source/PerformanceProtocol.h ../source/Banks.h ../source/MotionNames.h ../source/ChainNames.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Wpedantic $(LDFLAGS) controller.c $(SDL_LIBS) -o "$@"
