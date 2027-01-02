// analyze/pointer_calls.hpp -- how many bytes of arguments the calls through a pointer take, worked out from the stack.
//
// A call through a pointer (`call [vtable + 0x14]`) does not say what its callee removes, and everything found on the stack after it hangs on that: the
// arguments of the calls that follow, and which local `[esp + 10h]` is. The function itself says it: it leaves with the stack as it came, the ways that meet
// have pushed the same, and the registers it saved are popped from where they were pushed. So every place has a depth, known or a sum with the removed bytes
// of the calls before it, and the places that agree solve for them. (SHELL32's 7FDC4872 hands the address of a local as the fifth argument of a method and
// calls through what the method put there: with the removed bytes guessed, the argument was lost and the address itself was called through.)
//
// Where several calls in a row share one sum, each is given what was pushed right before it, when that comes to the sum; when it does not, none is given.
#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>

#include "analyze/conventions.hpp"
#include "analyze/native.hpp"

namespace cb::analyze::pointer_calls {

struct Call {
    std::int64_t bytes = 0;      // its arguments; -1: nothing says how many
    bool caller_removes = false; // the caller removes them (`add esp, bytes` right after it): a C function; otherwise the callee does
    bool alone = true;           // its count follows from the stack alone (false: one of several that share a sum, or nothing after it says)
    bool object = false;         // it seems to be handed something in ECX as well (a C++ method its object)
    bool method = false;         // and that is sure: the call goes through the table of the object in ECX, which is not pushed as well
    int registers = 0;           // the arguments that are surely in registers: 1, in ECX; 2, in ECX and EDX (__fastcall). Something is put there right before the call
                                 // that nothing else reads: the HAL's table, `mov edx, [ecx+14h] / mov ecx, [edi] / call [eax+14h]`
    bool guessed = false;        // several share a sum and the function has a frame, so nothing says whether what was pushed before each comes to it
    std::int64_t field = -1;     // where in what a register points at the pointer is (`call [edi + 1310h]`); -1: somewhere else
};

// The bytes of arguments an import removes ("USER32!MessageBoxA"): nullopt when not known.
using ImportBytes = std::function<std::optional<std::int64_t>(const std::string& name)>;

// Whether a function hands its call on to code that takes off its arguments, as many as there are: it moves its return address over its first argument
// (`mov eax, [esp+4] / pop [esp] / call far [gate]`, KERNEL32's way into the drivers, whose services take one to nine). Each call of it has its own count.
// So does one that has the service's number itself (`mov eax, 10001h / call far [gate]`): it has pushed nothing, and the service goes back to its caller.
bool hands_on(const Function& function);

// The calls through a pointer, and of a function that hands on, of one function (32-bit code) whose arguments are known, by the call's address.
// `arguments`, when given, is set to the bytes of its own arguments the function is seen to reach by ESP (`[esp + 18h]` after two pushes and a call): what
// a function without a frame reads after its first call is only known from the depth there.
std::map<Va, Call> of_function(Image& image, Va start, const conventions::Facts& facts, const ImportBytes& imports, std::int64_t* arguments = nullptr);

// Those of every function.
std::map<Va, Call> of_image(Image& image, const conventions::Facts& facts, const ImportBytes& imports);

// The calls of a function with a name (a direct one, an import's) that say their own count: the caller takes off N bytes right after the call, and N bytes
// were pushed straight before it, with no other call between and no other way in. By the call's address. (A function with `...` takes another count at every call,
// and where the stack before the call was not known its arguments were lost: ROUTE's `PutMsg();`, with four pushes before it and `add esp, 10h` behind.)
std::map<Va, std::int64_t> counted_calls(const Function& function);

// Whether the C library's function of this name takes no arguments: what is pushed in front of it is a later call's.
bool takes_nothing(std::string_view import);

// Whether a function widens a byte to two at every return (`movzx ax, byte [ecx] / ret`): it returns two bytes, and a caller through a pointer reads both.
bool returns_a_word(const Function& function);

}  // namespace cb::analyze::pointer_calls
