# Makefile - builds replay (the editor and player) on Linux, macOS and Windows
# with MinGW / MSYS2 / Cygwin's mingw gcc. (Windows with Visual Studio: Make.bat.)
#
#   make                    a build (-O2)
#   make debug              -O0 -g (the C² library is kept: `make tidy` rebuilds it)
#   make release            -O3, NDEBUG
#   make test               the tests (replay --test): the world, the systems, games, rendering (against editor/tests/*.png)
#   make shaders            editor/render/shaders/*.vert|frag -> shaders.h (editor/tools/shaders.py)
#   make tidy               removes what a build made
#   make SDL_DIR=/opt/sdl3  SDL3 from a folder of your own (its include/ and lib/)
#
# Needs SDL3 (3.4 or newer): Linux, your distro's libsdl3-dev or a build of your own; macOS, `brew install sdl3`;
# Windows, editor/engine/3rd/sdl3/x64/SDL3.dll (linked directly, copied beside replay.exe). C² is editor/engine/3rd/c2,
# built once as a static library (libc2.a: editor/engine/c2lib.c and MIR). The UI is our own (editor/ux, editor/ui2d).

# One translation unit: replay.c includes the program's other .c files (each #undefs its own macros at its end)
SRC     = replay.c
DEPS    = $(wildcard editor/*.c editor/*.h editor/*/*.c editor/*/*.h editor/render/shaders/*.h editor/engine/3rd/ufbx/*)
CC     ?= cc
OPT    ?= -O2
comma  := ,
CFLAGS += -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers
LIBS    = -lm

ifeq ($(OS),Windows_NT)                 # MinGW, MSYS2, Cygwin (x86_64-w64-mingw32-gcc)
  EXE    = replay.exe
  CFLAGS += -Ieditor/engine/3rd
  SDL    = editor/engine/3rd/sdl3/x64/SDL3.dll
  ifeq ($(CC),cc)
    CC   = gcc
  endif
else
  EXE    = replay
  LDFLAGS += -Wl,-rpath,'$$ORIGIN'
  UNAME := $(shell uname -s)
  ifneq ($(SDL_DIR),)
    CFLAGS += -I$(SDL_DIR)/include
    SDL  = $(if $(wildcard $(SDL_DIR)/lib/libSDL3.a),$(SDL_DIR)/lib/libSDL3.a,-L$(SDL_DIR)/lib -lSDL3 -Wl,-rpath,$(SDL_DIR)/lib)
  else
    CFLAGS += $(shell pkg-config --cflags sdl3 2>/dev/null)
    SDL  = $(shell pkg-config --libs sdl3 2>/dev/null || echo -lSDL3)
  endif
  ifeq ($(UNAME),Linux)
    LIBS += -ldl -lpthread
  endif
endif

C2LIB   = libc2.a
# MIR: NDEBUG turns its internal checks off (one trips on valid code); gcc miscompiles mir.c without
# -fno-tree-sra (as MIR's own build notes), which clang neither needs nor takes
IS_CLANG := $(findstring clang,$(shell $(CC) --version 2>/dev/null))
MIRFLAGS = -O2 -DNDEBUG -fsigned-char -w $(if $(IS_CLANG),,-fno-tree-sra -Wno-abi)

all: $(EXE)

$(C2LIB): editor/engine/c2lib.c editor/engine/3rd/c2/c2.h $(wildcard editor/engine/3rd/c2/3rd/*.c editor/engine/3rd/c2/3rd/*.h)
	mkdir -p .build
	$(CC) $(MIRFLAGS) -c editor/engine/3rd/c2/3rd/mir.c -o .build/mir.o
	$(CC) $(MIRFLAGS) -c editor/engine/3rd/c2/3rd/mir-gen.c -o .build/mir-gen.o
	$(CC) -O2 -DNDEBUG -w -c editor/engine/c2lib.c -o .build/c2lib.o
	ar rcs $@ .build/c2lib.o .build/mir.o .build/mir-gen.o

$(EXE): $(SRC) $(DEPS) $(C2LIB)
	$(CC) $(OPT) $(CFLAGS) $(SRC) $(C2LIB) -o $@ $(SDL) $(LIBS) $(LDFLAGS)
ifeq ($(OS),Windows_NT)
	cp -f editor/engine/3rd/sdl3/x64/SDL3.dll .
endif

test: $(EXE)
	./$(EXE) --test

shaders:
	python3 editor/tools/shaders.py

debug:
	$(MAKE) OPT="-O0 -g" -W replay.c $(EXE)
release:
	$(MAKE) OPT="-O3 -DNDEBUG" -W replay.c $(EXE)
tidy:
	rm -rf replay replay.exe replay2 replay2.exe *.o *.obj *.pdb *.ilk *.lib *.exp *.a SDL3.dll test_gpu.png test_cpu.png test_3d_gpu.png test_3d_cpu.png .build

.PHONY: all debug release test shaders tidy
