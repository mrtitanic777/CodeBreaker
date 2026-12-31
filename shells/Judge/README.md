# Judge.exe

## Purpose

What a hypervisor is to a kernel, this is to CodeBreaker: a program of its own that nothing else can answer for. It is
given a module and its rebuild, runs each original function and its rebuilt one side by side from the same state, and records what it
saw in the function store. The store refuses a "verified" or "weak" from any other program
([the kernel's design](../../docs/design/kernel.md)).

It makes nothing: the decompiler, the source writers and the compilers are not in it
([lane_makers.cpp](../../subsystems/Engine/src/lane_makers.cpp) names them, and this program never calls it).

Other programs start it (`engine/judge_program.hpp`) and give it a folder: the job (the module, the state folder, the settings), the build to judge, and room for its answer. It
tells how far it is in a file, stops when asked, and starts further copies of itself to judge on every processor.

It guards against mistakes, not against people: whoever can write the store's files can write anything in them.

When it crashes (Windows), it leaves the stacks of its threads and a minidump in the state folder's `judge_crashes`; the message of the program that asked
names the file, and the last three are kept.

## Exports

None: a program.

## Dependencies

Core.Jobs.lib, Core.Store.lib, Decompiler.lib, Engine.lib, Runtime.lib
