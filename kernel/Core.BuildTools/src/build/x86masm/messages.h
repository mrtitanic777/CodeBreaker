// build/x86masm/messages.h -- the messages: their numbers, and their text.
#pragma once

namespace cb_wasm {

inline constexpr int MAX_MESSAGE_SIZE = 128;

// Those of the inline assembler (the same file) count from 1, the assembler's own from 200, so that a
// message keeps the number it has in Open Watcom's assembler.
enum Message : unsigned {
    BEFORE_SHARED = 0,
#define pick(name, english, japanese) name,
#include "build/x86cc/asm/wasmc.msg"
    AFTER_SHARED,
    BEFORE_OWN = 199,
#include "build/x86masm/wasms.msg"
#undef pick
    AFTER_OWN
};
static_assert(AFTER_SHARED <= BEFORE_OWN);

const char* message_text(unsigned number);

}  // namespace cb_wasm
