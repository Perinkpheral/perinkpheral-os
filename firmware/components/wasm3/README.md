# wasm3

The interpreter core of [Wasm3](https://github.com/wasm3/wasm3) v0.9.0
(MIT, see `wasm3/LICENSE`): the eleven source files of the engine,
without WASI and without the libc bindings. The interpreter's limits are
in `m3_limits.h`, one set for the firmware, the simulator and the host tests:
each build includes it first, so a module the simulator compiles also
compiles on the device. The platform defines are in `CMakeLists.txt`.

## The two local changes

`wasm3/m3_exec.h`, operations `ContinueLoop` and `ContinueLoopIf`: each
calls `m3_Yield()` before it goes round again, as `Call` already does.
Upstream yields only on calls, so a loop that calls nothing can never be
interrupted, and one such loop in an application would hang Perinkpheral OS.
The lines are marked `perinkpheral`. When updating Wasm3, carry them
over or check whether upstream has closed its own TODO at that spot.

`wasm3/m3_core.c`, the allocator: with `d_m3ApplicationArea` defined the
interpreter's `calloc`, `free` and `realloc` are those of `m3_area.c`,
which reserves a 112 KB application arena at startup: the module's memory, at most
64 KB, and the interpreter's allocations and contract scratch memory. Unloading the application resets
the arena. Perinkpheral OS storage and network services have separate allocations;
this isolation applies to interpreter memory. The lines are marked `perinkpheral`.

`m3_budget_compile.c` compiles the unchanged upstream compiler with a dispatch
macro that forces a deadline check after `memory.fill`, `memory.copy` and `memory.init`. Bulk
operations can otherwise run without a call or backward branch for an entire
handler. Ordinary calls and loop turns sample the clock once per 1024 yields;
host calls also force a check, and overdue returns are rejected. Firmware, host tests and the simulator use this wrapper.
