// A recompiled title's code as a library of a native program in Native Dashboard's process (TU0's Windows build,
// Minecraft/Xbox360-Edition/TU0-Snapshot docs/online.md): the program calls guest functions of the title (the console's
// QNet, XRNM and XHV as the title linked them) and gives the guest code host functions to call back (its interfaces'
// callbacks). StartTitleLibrary (main.cpp) brings up the console without the title's own thread; one guest thread here
// (16 MiB host stack, as every guest thread) runs the title's C runtime start-up (the routines its entry calls before
// main); each thread of the program that calls in becomes a guest thread of its own, and a call made from inside a host
// function the guest code called runs there at once, as a call on the console would.
#include "kernel/kernel.h"
#include "log.h"
#include "memory.h"
#include "modules.h"

#include <ppc_context.h>

#include <array>
#include <condition_variable>
#include <cstring>
#include <thread>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <mutex>
#include <utility>
#include <vector>

const modules::LoadedModule& StartTitleLibrary(const std::filesystem::path& folder); // main.cpp

// A host function the guest code calls: its integer arguments r3..r10 (args[0..7]); further arguments are read with
// X360LibraryStackArg. Its result goes in r3.
using X360HostFunction = uint64_t (*)(void* user, const uint64_t* args);

namespace
{
    struct Request
    {
        uint32_t address = 0;
        uint64_t args[16]{};
        uint32_t count = 0;
        double fargs[8]{};
        uint32_t fcount = 0;
        uint64_t result = 0;
        double fresult = 0;
    };

    std::mutex g_mutex;
    std::condition_variable g_done;
    std::vector<uint32_t> g_init;
    bool g_ready = false;
    kernel::GuestThread* g_service = nullptr;
    thread_local PPCContext* t_context = nullptr;   // the guest thread's registers while guest code runs on it
    thread_local PPCContext* t_attached = nullptr;  // a program thread made a guest thread by its first call

    void platform_sleep_forever() { std::this_thread::sleep_for(std::chrono::hours(24)); }

    void Run(PPCContext& ctx, Request& r)
    {
        PPCRegister* gpr[8] = { &ctx.r3, &ctx.r4, &ctx.r5, &ctx.r6, &ctx.r7, &ctx.r8, &ctx.r9, &ctx.r10 };
        PPCRegister* fpr[8] = { &ctx.f1, &ctx.f2, &ctx.f3, &ctx.f4, &ctx.f5, &ctx.f6, &ctx.f7, &ctx.f8 };
        for (uint32_t i = 0; i < r.count && i < 8; i++)
            gpr[i]->u64 = r.args[i];
        for (uint32_t i = 0; i < r.fcount && i < 8; i++)
            fpr[i]->f64 = r.fargs[i];
        // Arguments past the eighth word: in a frame of the caller's own below r1, where the callee reads them
        // (r1 + 0x50 + 8n at its entry, the word's low half at + 4: kernel::StackArg32).
        const uint32_t sp = ctx.r1.u32;
        if (r.count > 8)
        {
            ctx.r1.u32 = (sp - (0x50 + 8 * (r.count - 8) + 0x10)) & ~0xFu;
            for (uint32_t i = 8; i < r.count; i++)
                guest::g_memory.Write64(ctx.r1.u32 + 0x50 + (i - 8) * 8, r.args[i]);
        }
        PPCContext* outer = t_context;
        t_context = &ctx;
        kernel::CallGuest(ctx, r.address);
        t_context = outer;
        ctx.r1.u32 = sp;
        r.result = ctx.r3.u64;
        r.fresult = ctx.f1.f64;
    }

    // The service thread's start routine (a dynamic export the guest thread starts at).
    PPC_FUNC(ServiceMain)
    {
        t_context = &ctx;
        for (uint32_t address : g_init)
        {
            Request r;
            r.address = address;
            r.count = 1;
            r.args[0] = 1;
            Run(ctx, r);
        }
        {
            std::lock_guard lock(g_mutex);
            g_ready = true;
        }
        g_done.notify_all();
        // The start-up thread stays (a console title's main thread does not end while it runs).
        for (;;)
            platform_sleep_forever();
    }

    // Host functions handed to the guest: each slot its own PPCFunc (the indirect-call table keeps no user data).
    constexpr int kHostSlots = 512;
    struct HostSlot
    {
        X360HostFunction function = nullptr;
        void* user = nullptr;
    };
    HostSlot g_slots[kHostSlots];
    int g_slotCount = 0;

    template <int N>
    void HostThunk(PPCContext& __restrict ctx, uint8_t*)
    {
        const uint64_t args[8] = { ctx.r3.u64, ctx.r4.u64, ctx.r5.u64, ctx.r6.u64, ctx.r7.u64, ctx.r8.u64, ctx.r9.u64,
            ctx.r10.u64 };
        PPCContext* outer = t_context;
        t_context = &ctx;
        const uint64_t result = g_slots[N].function(g_slots[N].user, args);
        t_context = outer;
        ctx.r3.u64 = result;
    }

    template <int... N>
    constexpr auto MakeThunks(std::integer_sequence<int, N...>)
    {
        return std::array<PPCFunc*, sizeof...(N)>{ &HostThunk<N>... };
    }
    constexpr auto kThunks = MakeThunks(std::make_integer_sequence<int, kHostSlots>());
    constexpr const char* kLibrary = "x360library";
}

// Brings up the console and the title in `folder` (its game: device), then runs the title's start-up routines `init`
// (each called with 1 in r3, on the service thread) before returning. 1 on success.
extern "C" __declspec(dllexport) int X360LibraryStart(const wchar_t* folder, const uint32_t* init, uint32_t count)
{
    if (g_service)
        return 1;
    StartTitleLibrary(std::filesystem::path(folder));
    g_init.assign(init, init + count);
    kernel::RegisterDynamicExport(kLibrary, 1, ServiceMain);
    kernel::ThreadParams params;
    params.stackSize = 0x40000;
    params.startAddress = kernel::BindDynamicExport(kLibrary, 1);
    params.mainThread = true;
    params.processType = kernel::kProcessTypeTitle;
    g_service = kernel::CreateThread(params);
    kernel::StartThread(g_service);
    std::unique_lock lock(g_mutex);
    g_done.wait(lock, [] { return g_ready; });
    Log("Title library: started ({} start-up routines)", count);
    return 1;
}

// Calls the guest function at `address` with integer arguments (r3..r10, then up to eight more on the stack) and
// floating-point ones (f1...): r3 after.
// The calling thread runs it as a guest thread of its own (made one on its first call, as a console title's own thread
// would be), so the guest code's locks and waits behave as on the console; on a guest thread already (a host function
// the guest called) the call nests there.
extern "C" __declspec(dllexport) uint64_t X360LibraryCall(uint32_t address, const uint64_t* args, uint32_t count,
    const double* fargs, uint32_t fcount)
{
    Request r;
    r.address = address;
    r.count = count < 16 ? count : 16;
    for (uint32_t i = 0; i < r.count; i++)
        r.args[i] = args[i];
    r.fcount = fcount < 8 ? fcount : 8;
    for (uint32_t i = 0; i < r.fcount; i++)
        r.fargs[i] = fargs[i];
    if (!t_context)
    {
        if (!t_attached)
        {
            kernel::ThreadParams params;
            params.stackSize = 0x40000;
            params.startAddress = kernel::BindDynamicExport(kLibrary, 1);
            params.processType = kernel::kProcessTypeTitle;
            kernel::GuestThread* thread = kernel::CreateThread(params);
            t_attached = kernel::AttachHostThread(thread);
        }
        t_context = t_attached;
        Run(*t_attached, r);
        t_context = nullptr;
        return r.result;
    }
    PPCContext saved = *t_context;
    Run(*t_context, r);
    const uint32_t sp = t_context->r1.u32;
    *t_context = saved;
    t_context->r1.u32 = sp;
    return r.result;
}

// A guest address that calls `function(user, args)`: for the guest's function pointers and interface tables. 0 when
// every slot is taken.
extern "C" __declspec(dllexport) uint32_t X360LibraryHostFunction(X360HostFunction function, void* user)
{
    std::lock_guard lock(g_mutex);
    if (g_slotCount >= kHostSlots)
        return 0;
    const int n = g_slotCount++;
    g_slots[n] = { function, user };
    kernel::RegisterDynamicExport(kLibrary, uint16_t(0x100 + n), kThunks[n]);
    return kernel::BindDynamicExport(kLibrary, uint16_t(0x100 + n));
}

// Argument `n` (zero-based, n >= 8) of the host function running on this thread: from the guest's stack.
extern "C" __declspec(dllexport) uint32_t X360LibraryStackArg(uint32_t n)
{
    return t_context ? kernel::StackArg32(*t_context, n) : 0;
}

// A guest-callable address for the system function `name` (an XAM or kernel import by the console's name,
// "XamShowFriendsUI"): the program calls the console's own XAM / kernel through X360LibraryCall with it. 0: the runtime
// has no implementation of it.
extern "C" __declspec(dllexport) uint32_t X360LibraryImport(const char* name)
{
    static std::mutex lock;
    static std::map<std::string, uint32_t> bound;
    std::lock_guard<std::mutex> hold(lock);
    if (auto it = bound.find(name); it != bound.end())
        return it->second;
    PPCFunc* func = kernel::FindImport(name);
    if (!func)
        return bound[name] = 0;
    const uint16_t ordinal = uint16_t(bound.size() + 1);
    kernel::RegisterDynamicExport("x360library-import", ordinal, func);
    return bound[name] = kernel::BindDynamicExport("x360library-import", ordinal);
}

// The host address of guest address `address` (guest memory is big-endian).
extern "C" __declspec(dllexport) uint8_t* X360LibraryTranslate(uint32_t address)
{
    return guest::g_memory.Translate(address);
}

// Zeroed guest memory for the program's own structures passed to the guest code, and its release.
extern "C" __declspec(dllexport) uint32_t X360LibraryAlloc(uint32_t size)
{
    return guest::g_memory.SystemAlloc(size, 16);
}
extern "C" __declspec(dllexport) void X360LibraryFree(uint32_t address)
{
    guest::g_memory.SystemFree(address);
}
