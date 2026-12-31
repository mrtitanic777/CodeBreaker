// decompile/engine/governor.hh -- the account of the memory the decompiler engine holds, and the limits on one function.
//
// It is compiled into the binaries that run the engine (decompiler.exe, Core.dll, the one CodeBreaker.exe) and is not part of the engine's library;
// governor_account.hh is how their operator new and delete tell it.
#pragma once

namespace governor {

// Functions analysed at once in this process: 1 lets a function that breaks a limit end the process (its caller starts it again).
extern int threads;

// The limits from the environment (CB_THREADS, CB_MEMORY_MB, CB_MAX_STEPS, CB_FUNCTION_SECONDS), for a program that runs the engine alone.
void set_up();

// The same limits inside the kernel: a function over one stops at its next check and fails; the process is never ended.
void set_up_in_kernel(long long memory_bytes, long long function_ms);

// This thread analyses functions: the limits look at it, until it gives its place back.
void claim_slot();
void release_slot();

void begin_function();
void end_function();

long long held_bytes();   // what the engine holds now

}  // namespace governor
