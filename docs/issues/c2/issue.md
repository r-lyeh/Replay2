# C² 1.0.3: a program compiled on one thread and run on another loses its call stack

Found by Replay² (C:\prj\replay2), which compiles a world's systems on worker threads (editor/engine/code.c,
`compile_many`) and runs them on the main thread. Reproduced alone by `repro.c` beside this file.

## What happens

With `C2_set_debug(c, 1)`, a script pushes a frame (`C2Frame`) for every call it makes, so that
`C2_backtrace()` and the crash report can say *where* (`f() at script.c:3`).

A program compiled on the thread that runs it works. A program compiled on another thread (one that
then calls `C2_thread_end()`, or simply exits) and run on the main thread has an **empty** call stack:

```
same thread: call stack has f
  f() at script.c:3

compiled on another thread: call stack is EMPTY
```

In Replay², the test "a crashing system: … and says where" fails as soon as more than one worker
compiles: the crash report has no line.

## Why

The scripts reach three of the host's thread-locals through globals bound **at link time**, with the
address of the *compiling* thread's copy (c2.h, the runtime's symbol table, about line 18351 and 18366):

```c
W(__c2_dbg_top, &host_dbg_top), W(__c2_dbg_hook, &host_dbg_hook), ...
W(__c2_throwing, &host_throwing),
```

and (c2.h about line 627, and 676):

```c
static C2_TLS void *host_dbg_top;   /* the innermost script frame */
static C2_TLS int host_dbg_hook;
static TLS int P##throwing, ...      /* host_throwing */
```

`&host_dbg_top` taken on thread A is A's slot. Code linked there keeps writing A's slot wherever it
runs, so:

1. **Call stacks.** Run on thread B, the frames go into A's `host_dbg_top`, while `C2_backtrace()` on B
   reads B's: empty. The same for `host_dbg_hook` (`C2_set_hook` set on B is never seen).
2. **Exceptions / sandbox.** `__c2_throwing` points at A's `host_throwing`: a throw (or a sandboxed
   `exit()` / `abort()`, which set `host_throwing = INT_MIN`) on B isn't seen by the script, and the
   script's checks read A's flag.
3. **Memory.** Once thread A has ended (`C2_thread_end()` frees its state, or the thread exits), its TLS
   block is gone: every call the script makes writes a pointer into freed memory. Two threads running
   programs compiled on the same thread also share (and corrupt) one stack.

## Reproduce

```
cc -O1 -g -I<c2 dir> repro.c <c2 lib> -lm -ldl -lpthread     (Linux: libc2.a from Replay²'s Makefile)
./a.out
```

Expected: both runs print `call stack has f` and `f() at script.c:3`.

On Windows (Replay²'s tree): `cl /O1 /Z7 /I editor\engine\3rd\c2 repro.c c2.lib` (pthread: use a
Windows thread, or the SDL thread in Replay²; the bug is the same).

## A fix, suggested

The scripts should reach the **running** thread's slot, not the compiling thread's. Some ways:

- **An accessor:** bind `__c2_dbg_top` (and the others) to functions, `void **host_dbg_top_at(void)`
  returning `&host_dbg_top`, called on the way in (once per call, or once per entry from the host).
  Cheapest when it's called once per entry and the pointer kept in a local.
- **Pass it in:** the host's entry thunk (`C2_get`'s function, `C2_call`) gives the script the slot.
- **Push/pop through calls:** `__c2_dbg_push(frame)` / `__c2_dbg_pop()` as host functions that touch
  the TLS themselves (one call per script call: slower, but simplest).

Whichever: the same for `__c2_dbg_hook` and `__c2_throwing`. A test: compile on a thread, end it with
`C2_thread_end()`, run on another, check `C2_backtrace()` and a `throw` caught by `C2_try` (and ASan
clean).

## Replay² meanwhile

`editor/engine/code.c` keeps `max_workers = 1` (systems compiled one after another on the main thread), with
`--threads N` / `code_threads(n)` for trying it. Once fixed: default 0 (one worker per core), and a
test that compiles in parallel and checks "and says where" (docs/DESIGN.md §39).
