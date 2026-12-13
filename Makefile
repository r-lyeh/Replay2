# Makefile - builds replay (the editor and player) on Linux, macOS and Windows
# with MinGW / MSYS2 / Cygwin's mingw gcc. (Windows with Visual Studio: Make.bat.)
#
#   make                    a build (-O2)
#   make debug              -O0 -g (the libraries are kept: `make tidy` rebuilds them)
#   make release            -O3, NDEBUG
#   make test               the tests (replay --test): the world, the systems, games, rendering (against editor/tests/*.png)
#   make shaders            editor/render/shaders/*.vert|frag -> shaders.h (editor/tools/shaders.py)
#   make tidy               removes what a build made
#   make SDL_DIR=/opt/sdl3  SDL3 from a folder of your own (its include/ and lib/)
#
# Needs SDL3 (3.4 or newer): Linux, your distro's libsdl3-dev or a build of your own; macOS, `brew install sdl3`;
# Windows, editor/engine/3rd/sdl3/x64/SDL3.dll (linked directly, copied beside replay.exe). C² is editor/engine/3rd/c2,
# built once as a static library (libc2.a: editor/engine/c2lib.c and MIR), and so are the rest of editor/engine/3rd
# (lib3rd.a: editor/engine/3rdlib.c, ufbx, Monocypher). The UI is our own (editor/ux, editor/ui2d).

# One translation unit: replay.c includes the program's other .c files (each #undefs its own macros at its end)
SRC     = replay.c
DEPS    = $(wildcard editor/*.c editor/*.h editor/*/*.c editor/*/*.h editor/render/shaders/*.h)
CC     ?= cc
OPT    ?= -O2
comma  := ,
CFLAGS += -std=c11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers
LIBS    = -lm

ifeq ($(OS),Windows_NT)                 # MinGW, MSYS2, Cygwin (x86_64-w64-mingw32-gcc)
  EXE    = replay.exe
  CFLAGS += -Ieditor/engine/3rd
  SDL    = editor/engine/3rd/sdl3/x64/SDL3.dll
  LIBS  += -lws2_32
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
LIB3    = lib3rd.a
# MIR: NDEBUG turns its internal checks off (one trips on valid code); gcc miscompiles mir.c without
# -fno-tree-sra (as MIR's own build notes), which clang neither needs nor takes
IS_CLANG := $(findstring clang,$(shell $(CC) --version 2>/dev/null))
MIRFLAGS = -O2 -DNDEBUG -fsigned-char -fno-strict-aliasing -w $(if $(IS_CLANG),,-fno-tree-sra -Wno-abi)

all: $(EXE)

# the other libraries (editor/engine/3rd: pictures, sounds, models, text, videos, signatures), once, optimized whatever OPT is
OBJS3   = .build/3rdlib.o .build/ufbx.o .build/monocypher.o .build/monocypher-ed25519.o
VPATH   = editor/engine:editor/engine/3rd/ufbx:editor/engine/3rd/monocypher
.build/%.o: %.c
	@mkdir -p .build
	$(CC) -O2 -DNDEBUG -fno-strict-aliasing -w -c $< -o $@
.build/3rdlib.o: $(wildcard editor/engine/3rd/stb/* editor/engine/3rd/koi/* editor/engine/3rd/webp/* editor/engine/3rd/dr_libs/* editor/engine/3rd/cgltf/* editor/engine/3rd/minih264/*)
.build/ufbx.o: editor/engine/3rd/ufbx/ufbx.h
.build/monocypher.o .build/monocypher-ed25519.o: $(wildcard editor/engine/3rd/monocypher/*.h)
$(LIB3): $(OBJS3)
	rm -f $@
	ar rcs $@ $(OBJS3)

$(C2LIB): editor/engine/c2lib.c editor/engine/3rd/c2/c2.h $(wildcard editor/engine/3rd/c2/3rd/*.c editor/engine/3rd/c2/3rd/*.h)
	mkdir -p .build
	$(CC) $(MIRFLAGS) -c editor/engine/3rd/c2/3rd/mir.c -o .build/mir.o
	$(CC) $(MIRFLAGS) -c editor/engine/3rd/c2/3rd/mir-gen.c -o .build/mir-gen.o
	$(CC) -O2 -DNDEBUG -w -c editor/engine/c2lib.c -o .build/c2lib.o
	ar rcs $@ .build/c2lib.o .build/mir.o .build/mir-gen.o

$(EXE): $(SRC) $(DEPS) $(C2LIB) $(LIB3)
	$(CC) $(OPT) $(CFLAGS) $(SRC) $(C2LIB) $(LIB3) -o $@ $(SDL) $(LIBS) $(LDFLAGS)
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
