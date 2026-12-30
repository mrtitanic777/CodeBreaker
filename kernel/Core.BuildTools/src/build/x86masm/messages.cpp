// build/x86masm/messages.cpp -- see messages.h.
#include "build/x86masm/messages.h"

namespace cb_wasm {

namespace {

constexpr const char* SHARED[] = {
#define pick(name, english, japanese) english,
#include "build/x86cc/asm/wasmc.msg"
};
constexpr const char* OWN[] = {
#include "build/x86masm/wasms.msg"
#undef pick
};

}  // namespace

const char* message_text(unsigned number) {
    if (number > BEFORE_SHARED && number < AFTER_SHARED) return SHARED[number - BEFORE_SHARED - 1];
    if (number > BEFORE_OWN && number < AFTER_OWN) return OWN[number - BEFORE_OWN - 1];
    return "";
}

}  // namespace cb_wasm
