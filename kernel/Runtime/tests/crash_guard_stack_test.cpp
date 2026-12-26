// core/crash_guard.hpp: a handler that needs more stack than Windows leaves by itself. cb-unity: alone (windows.h)
#ifdef _WIN32
#include <thread>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "core/crash_guard.hpp"
#include "core/testing.hpp"

namespace {

volatile bool g_stack_test_enough = false;

int stack_test_deeper(volatile char* above) {
    volatile char here[256];
    here[0] = above == nullptr ? 1 : static_cast<char>(above[0] + 1);
    if (g_stack_test_enough) return here[0];
    return stack_test_deeper(here) + here[0];
}

LONG CALLBACK stack_test_handler(EXCEPTION_POINTERS*) {
    volatile char used[24 * 1024];
    for (int i = static_cast<int>(sizeof used) - 1; i >= 0; i -= 1024) used[i] = 1;
    return EXCEPTION_CONTINUE_SEARCH;
}

CB_TEST("core.crash_guard.the_stack_used_up_leaves_room_for_the_handlers", [] {
    if (GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadStackGuarantee") == nullptr)
        throw cb::testing::Skipped("this Windows keeps no stack back");
    PVOID const handler = AddVectoredExceptionHandler(1, &stack_test_handler);
    std::thread([] {
        for (int i = 0; i < 2; ++i) CB_CHECK_EQ(cb::run_guarded([](void*) { stack_test_deeper(nullptr); }, nullptr), 0xC00000FDu);
    }).join();
    RemoveVectoredExceptionHandler(handler);
});

}  // namespace
#endif
