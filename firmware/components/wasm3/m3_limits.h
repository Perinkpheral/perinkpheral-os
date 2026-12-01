/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 GrakovNe
 *
 * The interpreter's limits, one set for every build of it: the firmware, the simulator and
 * the host tests. Each build includes this file first (-include) in wasm3 and in every file
 * that includes wasm3's headers, so a module the simulator accepts compiles on the device.
 */
#pragma once

/* Slots of one function, its locals and operand stack together. Block nesting follows as
 * d_m3ValCtrlDepth = 256 / 8 = 32. wasm3's default for small devices. */
#define d_m3MaxFunctionStackHeight 256
/* Constants of one function kept in its constant table. */
#define d_m3MaxConstantTableSize   64
/* Operations dispatched one by one: the small-device setting, less stack per operation. */
#define d_m3CascadedOpcodes        0

/* Compiled code is kept in pages of this size; the default is 32 KB. Measured, an
 * application takes 6-8 KB less of its area with these than with pages of 4 KB. */
#define d_m3CodePageAlignSize    512
/* Initial allocation and growth are capped at one standard page of 64 KB. */
#define d_m3MaxLinearMemoryPages 1

/* How much of the host task's stack an application may take by calling itself deeper and
 * deeper; past it the call traps. The budget is in bytes: a build whose frames are larger
 * (the host tests, built with sanitizers) defines its own before this file. */
#ifndef d_m3MaxNativeStack
#define d_m3MaxNativeStack 6144
#endif

#define d_m3VerboseErrorMessages 0
#define d_m3LogOutput            0

/* What an application may be made of is kept to what a small module built without a C
 * library uses. No floating point: the chip has no FPU and every such operation would be
 * the host's soft float, 34 KB of it; a module with float operations loads and traps when it
 * gets to one, and tools/perinkpheral refuses it at build time. No reference types, extended
 * constants or compact imports: a module may still have its one table of functions and call
 * through it. */
#define d_m3HasFloat          0
#define d_m3HasRefTypes       0
#define d_m3HasExtendedConst  0
#define d_m3HasCompactImports 0
