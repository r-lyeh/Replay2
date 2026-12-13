// c2lib.c: C² (editor/engine/3rd/c2, github.com/r-lyeh/C2), the compiler and its JIT, as a library: this file and
// MIR's two (editor/engine/3rd/c2/3rd/mir.c, mir-gen.c) make c2.lib / libc2.a, built once (Make.bat, Makefile)
// and linked by replay2: the engine's own sources never compile MIR again.
// MIR wants NDEBUG (its internal checks are for its developers, and one trips on valid code); gcc also needs
// -fno-tree-sra for mir.c (Makefile).
#define C2_IMPLEMENTATION
#include "3rd/c2/c2.h"
