#include "CrashGuard.hpp"

#if defined(_MSC_VER)
#include <excpt.h>
#include <malloc.h>

namespace {

constexpr unsigned long AccessViolation = 0xC0000005, IllegalInstruction = 0xC000001D, DivideByZero = 0xC0000094, StackOverflow = 0xC00000FD;

int IsCrash(unsigned long code) {
    return code == AccessViolation || code == IllegalInstruction || code == DivideByZero || code == StackOverflow
               ? EXCEPTION_EXECUTE_HANDLER
               : EXCEPTION_CONTINUE_SEARCH;
}

}  // namespace

std::uint32_t Core::RunGuarded(void (*operation)(void*), void* context) {
    unsigned long code = 0;
    __try {
        operation(context);
        return 0;
    } __except (IsCrash(code = _exception_code())) {
    }
    if (code == StackOverflow) {
        _resetstkoflw();  // (the page that catches the next one)
    }
    return static_cast<std::uint32_t>(code);
}

#else

std::uint32_t Core::RunGuarded(void (*operation)(void*), void* context) {
    operation(context);
    return 0;
}

#endif
