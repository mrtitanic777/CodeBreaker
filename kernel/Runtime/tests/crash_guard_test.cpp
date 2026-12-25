// core/crash_guard.hpp: a crash comes back as its code, again and again, on several threads at once; an exception as itself.
#include "core/crash_guard.hpp"

#include <atomic>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "core/sys.hpp"
#include "core/testing.hpp"

namespace {

void write_nowhere(void*) {
    volatile int* volatile nowhere = nullptr;
    *nowhere = 1;
}

volatile bool g_enough = false;

int deeper(volatile char* above) {
    volatile char here[4096];
    here[0] = above == nullptr ? 1 : static_cast<char>(above[0] + 1);
    if (g_enough) return here[0];
    return deeper(here) + here[0];
}

CB_TEST("core.crash_guard.an_operation_runs_and_its_exception_is_its_own", [] {
    int ran = 0;
    CB_CHECK_EQ(cb::run_guarded([](void* count) { ++*static_cast<int*>(count); }, &ran), 0u);
    CB_CHECK_EQ(ran, 1);
    std::string said;
    try {
        cb::run_guarded([](void*) { throw std::runtime_error("mine"); }, nullptr);
    } catch (const std::runtime_error& e) {
        said = e.what();
    }
    CB_CHECK_EQ(said, "mine");
});

CB_TEST("core.crash_guard.a_crash_is_a_code", [] {
    if (!cb::sys::kWindows) return;
    for (int i = 0; i < 3; ++i) CB_CHECK_EQ(cb::run_guarded(&write_nowhere, nullptr), 0xC0000005u);
    // the inner of two takes it, and the outer goes on
    std::uint32_t inner = 0;
    CB_CHECK_EQ(cb::run_guarded([](void* code) { *static_cast<std::uint32_t*>(code) = cb::run_guarded(&write_nowhere, nullptr); }, &inner), 0u);
    CB_CHECK_EQ(inner, 0xC0000005u);
    std::atomic<int> right = 0;
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t)
        threads.emplace_back([&] {
            for (int i = 0; i < 50; ++i) right += cb::run_guarded(&write_nowhere, nullptr) == 0xC0000005u;
        });
    for (std::thread& thread : threads) thread.join();
    CB_CHECK_EQ(right.load(), 400);
});

CB_TEST("core.crash_guard.the_stack_used_up_is_a_code_twice", [] {
    if (!cb::sys::kWindows) return;
    std::thread([] {
        for (int i = 0; i < 2; ++i) CB_CHECK_EQ(cb::run_guarded([](void*) { deeper(nullptr); }, nullptr), 0xC00000FDu);
    }).join();
});

}  // namespace
