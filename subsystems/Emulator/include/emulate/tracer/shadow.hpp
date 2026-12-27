// shadow.h -- the path explorer's symbolic shadow of a run (shadow.cc), as the recorders call it:
// stepped before each instruction, told of each call the environment answered, of memory it
// wrote and registers it set.  The recorders make these calls from the C++ hooks.
#pragma once
#include <cstdint>

#include "emulate/tracer/libs.hpp"

namespace cb::emulate::tracer {

struct Shadow;

void sh_step(Shadow *s, uc_engine *uc, uint64_t address, uint64_t cs_base);
// after_call(m, symbolic_result, value, args_at, nargs, why, word[, carry[, turn]]): the result is an input of its own for each of the first
// calls that say their turn (from 0; native_trace::kTurns), and one for all others
void sh_after_call(Shadow *s, uc_engine *uc, bool symbolic, uint64_t value, bool has_args_at = false,
                   uint64_t args_at = 0, int64_t nargs = 0, const char *why = nullptr, int word = 2,
                   uint64_t carry = 0, int64_t turn = -1);
void sh_written(Shadow *s, uint64_t at, uint64_t size);
// A dword a call gave back at `at`: an input of the run, known by its place (native_trace::GivenBack).
void sh_given(Shadow *s, uint64_t at, uint32_t value, int64_t place);
void sh_forget(Shadow *s, const char *name);
uint64_t sh_segbase(Shadow *s, uc_engine *uc, uint64_t sel);

}  // namespace cb::emulate::tracer
