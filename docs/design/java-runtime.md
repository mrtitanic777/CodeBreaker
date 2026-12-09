[Documentation](../README.md) / Design

# Memory in converted Java programs

How a converted Java program frees its objects. The collector described here is `config/java/platform/pc/companions/CbjGc.cpp`; the
runtime headers it works with are in `config/java/platform/canonical`. For using the Java tools, see the [Java guide](../guides/java.md).
This is the Java lane's PC build (`codebreaker java port`), not the translator's C and C++17 back ends; their memory is in
[the translator](translator.md#memory).

## At a glance

| Question | Answer |
|---|---|
| The problem | Converted objects were never freed, so everything Java would have collected leaked |
| The answer | A conservative mark-sweep collector that replaces `operator new` and `operator delete` |
| What stays the same | Hot paths and the converter: field access, calls and array access stay plain |
| Where it runs | The PC build, Windows x86 and x64. Not on Xbox 360 |
| The biggest limit | Collection stops the world: pauses reach 30 to 110 ms on 64-bit and 275 ms on 32-bit |

**Jump to:** [The problem](#the-problem) · [The choice](#the-choice) · [How it works](#how-it-works) · [Settings](#settings) ·
[What must hold for it to be right](#what-must-hold-for-it-to-be-right) · [Measured](#measured-2026-11-27-a-busy-16-core-machine) ·
[Limits](#limits)

## The problem

A converted program keeps Java's object model: an object is a plain C++ object reached through a raw pointer (`World* worldObj`), a
field read is a load and a call is a C++ call. Nothing freed an object (`System.gc()` did nothing), so every object that Java would
have collected, and that the converter's ownership analysis did not delete, leaked.

Arrays (`JArray`) count their references and free themselves. This page is about everything else.

What Java needs:

- Objects die when nothing reaches them, cycles included (an entity points at its world and the world lists its entities).
- Any thread may hold or hand over references. Minecraft runs a game thread, chunk and network threads, and the audio callback runs on
  SDL's own thread.
- Nothing in a hot path changes: field access, calls and array element access stay plain.

## The choice

Three designs were weighed:

| Design | Hot paths | Cycles | Converter changes | Verdict |
|---|---|---|---|---|
| Reference counting (smart pointers in every field and local) | Every pointer store and copy becomes an interlocked increment and decrement | Leak, so a cycle collector is needed on top | Every field, local, parameter and return type changes | Slower, and the largest change |
| Precise tracing (the emitter writes a trace function per class) | Unchanged | Collected | A trace method in every class, every runtime container made traceable, every golden changes; stacks still need a conservative scan | A large change, and still conservative at the roots |
| **Conservative mark-sweep over the whole C++ heap** | **Unchanged** | **Collected** | **None: the collector replaces `operator new`** | **Chosen** |

The collector replaces the program's global `operator new` and `operator delete`. Every C++ allocation (objects, the storage of
`JList`, `JMap` and `JSet`, strings, boxes, array blocks) comes from its heap, and a block that nothing reaches is reused. It does not
move blocks, so raw pointers stay valid.

It is conservative: any word that looks like a pointer into a block keeps that block alive, interior pointers too (a pointer to a
base subobject, or the element pointer a `JArray` holds).

Two things stay as they were:

- An explicit `delete` still frees at once, and `JArray` blocks still free themselves when their last reference goes. The collector
  only takes what nothing reaches.
- No destructor runs for a collected object (Java has none). What it owned is unreachable with it and is collected too.

## How it works

- **Heap.** 48 block sizes from 16 bytes to 128 KB (16-byte steps up to 128, then four per power of two), each twice: blocks that may
  hold pointers, and "atomic" blocks that never do and are never scanned.
  - A size's blocks live in segments of 256 KB or more from the OS (`VirtualAlloc`), each with an allocated and a marked bitmap.
  - Blocks over 128 KB are regions of their own, and a few freed ones (16 MB in all) are kept for reuse.
  - A two-level page map (64 KB pages) finds the segment of any address, and a reciprocal multiply finds the block.
  - Pointer blocks are zeroed when handed out, so none carries stale pointers.
- **Allocation without a lock.** A thread claims free blocks a bitmap word at a time (about 16 KB of a size) under the heap's lock
  and hands them out from its own cache with no lock and no atomic operation. A free clears the block's bit with one atomic AND.
  Freed blocks are reused before the heap grows.
- **Pointer-free blocks.** A `JArray` of a scalar type (int, byte, float and so on), the NIO buffers' bytes and the decoded audio are
  allocated atomic (`cbjAllocAtomic`, `CbjAtomicAllocator`).
  - So chunk data, light maps and vertex, pixel and sample buffers are never scanned.
  - Their numbers cannot be taken for pointers, and marking skips most of the heap's bytes.
- **When.** A collection runs in the allocating thread when the live bytes have grown by half since the last one, and by at least
  64 MB (32 MB in a 32-bit program).
  - `System.gc()` collects at once.
  - Empty segments are kept up to what the program will fill before the next collection; the rest go back to the OS.
- **Roots.** The program image's writable sections (statics), and the registers and stack of every attached thread, from its stack
  pointer to its base.
  - A thread attaches on its first allocation, when a `Thread` starts it, or through the attach hook (the SDL audio callback calls
    it).
  - An ended thread is detached at the next collection.
- **Stop the world.** The collector holds the heap's lock, suspends every other attached thread, marks, resumes them and sweeps.
  - The marker calls nothing that takes a lock a suspended thread could hold (no `malloc`, no stdio).
  - While a `Thread` is being started, collections wait: its object is reachable only through the new OS thread's start argument
    until the thread runs.

## Settings

Environment variables:

| Variable | Effect |
|---|---|
| `CBJ_GC=0` | Never collect; the heap only grows |
| `CBJ_GC_LOG=1` | Print each collection to stderr: the pause, the live bytes before and after, what reached them, what the heap holds from the OS |
| `CBJ_GC_LOG=2` | Also print where the process's private memory is, at each collection and each new high |

## What must hold for it to be right

- **Every reference is in a scanned place:** an attached thread's stack or registers, a static, or a block of the heap. Memory from
  `malloc`, the OS or a DLL is not scanned. The runtime keeps no references there (no SDL user data, no thread-local references, no
  `malloc` in the PC layer).
- **The C++ library allocates through the replaced `operator new`.** The generated CMake links libstdc++ statically for MinGW
  builds, because a DLL libstdc++ allocates strings with its own `operator new`. A pointer the collector did not allocate, handed to
  its `operator delete`, goes to `free`.
- **Pointers are not hidden** (no XOR-ed or compressed pointers). Converted code and the runtime have none.
- **The collector is a PC companion** for Windows x86 and x64 (MinGW GCC, Clang, MSVC). The Xbox 360 build shares the canonical
  headers, but the hooks in `JArray.h` stay null there: plain `operator new`, no collection.

## Measured (2026-11-27, a busy 16-core machine)

Allocation, a standalone test, best of three, in milliseconds, collector against the C heap (64-bit):

| Test | MinGW GCC | MSVC |
|---|---|---|
| 20 M small objects made and dropped (collected) against made and deleted (C heap) | 430 against 889 | 242 against 960 |
| 20 M small objects made and deleted | 892 against 853 | 374 against 960 |
| 200 k `int[8192]` temporaries | 53 against 59 | 49 against 67 |
| 4 threads, 5 M small objects each | 238 against 362 | 162 against 378 |

Peak private memory in MB, before and after, each run converting, building with MinGW, entering a world, walking, opening the
inventory and quitting cleanly (exit 0). The Direct3D 8 column lists one number per run:

| Version | Direct3D 8 (32-bit) | OpenGL (64-bit) | Direct3D 11 (64-bit) |
|---|---|---|---|
| in-20091231-2255 | 1542, 3630 (killed at 600 s), 376 to 475, 489, 479 | — | — |
| in-20100110 | 300, 285, 199 to 282, 228, 228 | 344 to 332 | 1200 to 1327 |
| a1.2.6 | — | 876 to 513 | 802 to 685 |
| b1.7.3 | — | 832 to 478 | 803 to 775 |
| b1.8.1 | — | 901 to 564 | 1017 to 837 |
| b1.9-pre5 | — | 682 to 488 | 709 to 603 |

The longest pause is 30 to 110 ms on 64-bit (marking about 150 to 250 MB of live objects) and up to 275 ms on 32-bit. In
in-20091231-2255 the pauses add up to 0.2 to 0.4% of the run. Most of a Direct3D 11 program's peak is the driver's, not the heap's.

## Limits

- The numbers are one machine on one day and were not measured again for this page.
- Collection is stop-the-world, so a large live heap gives pauses of the size above.
- There is no collector on Xbox 360; a converted console program frees only what the converter's ownership analysis deletes.

The full record, as of 3.0.0: [RUNTIME_MEMORY.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/java/RUNTIME_MEMORY.md).
