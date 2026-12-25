#include "core/unicorn_api.hpp"

#include <cstring>

#include "core/crash_guard.hpp"
#include "core/testing.hpp"

#ifdef _WIN32
#include <windows.h>

// Unicorn fills its code buffer with its own stores and with the C runtime's memcpy: either may be the first to touch a part of it that is not
// committed, also in the last 4 MB, where Unicorn's own handler asks for more than is left and the process dies.
CB_TEST("core.unicorn_api.the_c_runtimes_copy_may_be_the_first_to_touch_the_code_buffers_end", [] {
    if (cb::emu::unicorn::is_own()) return;   // (no Unicorn here, so no buffer of its)
    const HMODULE runtime = GetModuleHandleW(L"vcruntime140.dll");
    if (runtime == nullptr) return;
    struct Copy {
        void*(__cdecl* memcpy)(void*, const void*, std::size_t);
        unsigned char* to;
        unsigned char from[64];
    } copy{};
    copy.memcpy = reinterpret_cast<decltype(copy.memcpy)>(reinterpret_cast<void*>(GetProcAddress(runtime, "memcpy")));
    CB_CHECK(copy.memcpy != nullptr);
    std::memset(copy.from, 0x5A, sizeof copy.from);
    constexpr std::size_t kLeft = 0x100000;   // (less than the 4 MB Unicorn asks for at a time)
    auto* const buffer = static_cast<unsigned char*>(VirtualAlloc(nullptr, kLeft, MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    CB_CHECK(buffer != nullptr);
    copy.to = buffer + 0x2000;
    const std::uint32_t crash = cb::run_guarded([](void* context) {
        const Copy& c = *static_cast<Copy*>(context);
        c.memcpy(c.to, c.from, sizeof c.from);
    }, &copy);
    CB_CHECK_EQ(crash, std::uint32_t{0});
    if (crash == 0) CB_CHECK(std::memcmp(copy.to, copy.from, sizeof copy.from) == 0);
    VirtualFree(buffer, 0, MEM_RELEASE);
});
#endif
