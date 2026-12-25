# Judge.exe

## Purpose

What a hypervisor is to a kernel, this is to CodeBreaker: a program of its own that nothing else can answer for. It takes a module,
builds it, runs each original function and its rebuild side by side from the same state, and records what it saw in the function
store. The store refuses a "verified" or "weak" from any other program ([the kernel's design](../../docs/design/kernel.md)).

Other programs start it (`engine/judge_program.hpp`) and give it a job file: the module, the state folder, and where to answer. It
tells how far it is in a file, stops when asked, and starts further copies of itself to judge on every processor.

It guards against mistakes, not against people: whoever can write the store's files can write anything in them.

## Exports

None: a program.

## Dependencies

Core.Jobs.lib, Core.Store.lib, Decompiler.lib, Engine.lib, Runtime.lib
