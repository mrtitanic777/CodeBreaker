// CB_KERNEL_TEST=1: checks of kernel imports the dashboard reaches rarely (run instead of the dashboard, after the
// kernel starts). The imports are called exactly as recompiled code calls them (their __imp__ functions, from a guest
// thread); the routines they call back (DPC, APC kernel / normal routines) are host functions given guest addresses
// through the dynamic-export range. Each check logs one line; the process exits with the number of failures.

#include "audio/apu.h"
#include "kernel/objects.h"
#include "kernel/profile_store.h"
#include "kernel/users.h"
#include "kernel/xam_avatar.h"
#include "kernel/xmp.h"
#include "settings.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <format>
#include <optional>
#include <string>
#include <thread>

PPC_EXTERN_FUNC(__imp__InterlockedPushEntrySList);
PPC_EXTERN_FUNC(__imp__InterlockedPopEntrySList);
PPC_EXTERN_FUNC(__imp__InterlockedFlushSList);
PPC_EXTERN_FUNC(__imp__QueryDepthSList);
PPC_EXTERN_FUNC(__imp__MmSetAddressProtect);
PPC_EXTERN_FUNC(__imp__KeInitializeEvent);
PPC_EXTERN_FUNC(__imp__KeSetEvent);
PPC_EXTERN_FUNC(__imp__KeWaitForSingleObject);
PPC_EXTERN_FUNC(__imp__KeDelayExecutionThread);
PPC_EXTERN_FUNC(__imp__KeInitializeTimerEx);
PPC_EXTERN_FUNC(__imp__KeSetTimerEx);
PPC_EXTERN_FUNC(__imp__KeCancelTimer);
PPC_EXTERN_FUNC(__imp__KeInitializeDpc);
PPC_EXTERN_FUNC(__imp__NtCreateTimer);
PPC_EXTERN_FUNC(__imp__NtSetTimerEx);
PPC_EXTERN_FUNC(__imp__NtClose);
PPC_EXTERN_FUNC(__imp__XamContentCreate);
PPC_EXTERN_FUNC(__imp__XamContentClose);
PPC_EXTERN_FUNC(__imp__XamContentDelete);
PPC_EXTERN_FUNC(__imp__XMsgInProcessCall);
PPC_EXTERN_FUNC(__imp__KeInitializeApc);
PPC_EXTERN_FUNC(__imp__KeInsertQueueApc);
PPC_EXTERN_FUNC(__imp__NtCreateMutant);
PPC_EXTERN_FUNC(__imp__NtReleaseMutant);
PPC_EXTERN_FUNC(__imp__NtWaitForSingleObjectEx);
PPC_EXTERN_FUNC(__imp__XeCryptMd5);
PPC_EXTERN_FUNC(__imp__XeCryptMd5Init);
PPC_EXTERN_FUNC(__imp__XeCryptMd5Update);
PPC_EXTERN_FUNC(__imp__XeCryptMd5Final);
PPC_EXTERN_FUNC(__imp__XeCryptHmacMd5Init);
PPC_EXTERN_FUNC(__imp__XeCryptHmacMd5Update);
PPC_EXTERN_FUNC(__imp__XeCryptHmacMd5Final);
PPC_EXTERN_FUNC(__imp__XeCryptDesParity);
PPC_EXTERN_FUNC(__imp__XeCryptDesKey);
PPC_EXTERN_FUNC(__imp__XeCryptDesEcb);
PPC_EXTERN_FUNC(__imp__XeCryptDes3Key);
PPC_EXTERN_FUNC(__imp__XeCryptDes3Cbc);
PPC_EXTERN_FUNC(__imp__XeCryptAesKey);
PPC_EXTERN_FUNC(__imp__XeCryptAesCbc);
PPC_EXTERN_FUNC(__imp__XeCryptBnQw_SwapDwQwLeBe);
PPC_EXTERN_FUNC(__imp__XeCryptBnQwNeRsaPubCrypt);
PPC_EXTERN_FUNC(__imp__RtlCompareStringN);
PPC_EXTERN_FUNC(__imp__RtlCompareUnicodeStringN);
PPC_EXTERN_FUNC(__imp__RtlUpcaseUnicodeChar);
PPC_EXTERN_FUNC(__imp__ObLookupThreadByThreadId);
PPC_EXTERN_FUNC(__imp__ObOpenObjectByPointer);
PPC_EXTERN_FUNC(__imp__ObDereferenceObject);
PPC_EXTERN_FUNC(__imp__NtAllocateVirtualMemory);
PPC_EXTERN_FUNC(__imp__NtProtectVirtualMemory);
PPC_EXTERN_FUNC(__imp__NtFreeVirtualMemory);
PPC_EXTERN_FUNC(__imp__RtlInitAnsiString);
PPC_EXTERN_FUNC(__imp__NtOpenFile);
PPC_EXTERN_FUNC(__imp__NtQueryVolumeInformationFile);
PPC_EXTERN_FUNC(__imp__NtQueryInformationFile);
PPC_EXTERN_FUNC(__imp__KeSetDisableBoostThread);
PPC_EXTERN_FUNC(__imp__NtDeleteFile);
PPC_EXTERN_FUNC(__imp__XamGetLanguageLocaleString);
PPC_EXTERN_FUNC(__imp__XamGetOnlineCountryFromLocale);
PPC_EXTERN_FUNC(__imp__XamGetOnlineLanguageAndCountryString);
PPC_EXTERN_FUNC(__imp__XamGetLocaleString);
PPC_EXTERN_FUNC(__imp__XamAvatarGetManifestLocalUser);
PPC_EXTERN_FUNC(__imp__XamAvatarGetManifestsByXuid);
PPC_EXTERN_FUNC(__imp__XamAvatarGetAssetsResultSize);
PPC_EXTERN_FUNC(__imp__XamAvatarGetAssets);
PPC_EXTERN_FUNC(__imp__XamAvatarGenerateMipMaps);
PPC_EXTERN_FUNC(__imp__XamAvatarSetManifest);
PPC_EXTERN_FUNC(__imp__xam_Ordinal_1509);
PPC_EXTERN_FUNC(__imp__xam_Ordinal_1510);
PPC_EXTERN_FUNC(__imp__XamAvatarLoadAnimation);
PPC_EXTERN_FUNC(__imp__XamAvatarBeginEnumAssets);
PPC_EXTERN_FUNC(__imp__XamAvatarEndEnumAssets);
PPC_EXTERN_FUNC(__imp__XamAvatarEnumAssets);
PPC_EXTERN_FUNC(__imp__XamAvatarGetMetadataRandom);
PPC_EXTERN_FUNC(__imp__xam_Ordinal_1516);
PPC_EXTERN_FUNC(__imp__xam_Ordinal_1517);
PPC_EXTERN_FUNC(__imp__XamAvatarGetMetadataSignedOutProfileCount);
PPC_EXTERN_FUNC(__imp__XamAvatarGetMetadataSignedOutProfile);

namespace
{
    using Clock = std::chrono::steady_clock;

    // Host routines with guest addresses (library "kernel_test").
    std::atomic<int> g_dpcCalls = 0;
    std::atomic<uint32_t> g_dpcContext = 0, g_dpcEvent = 0;
    std::atomic<int> g_apcCalls = 0;
    std::atomic<uint32_t> g_apcContext = 0, g_apcArgument1 = 0;
    std::atomic<int> g_kernelRoutineCalls = 0, g_normalCalls = 0;
    std::atomic<uint32_t> g_normalContext = 0;

    PPC_FUNC(TestDpcRoutine) // (Dpc, DeferredContext, SystemArgument1, SystemArgument2)
    {
        g_dpcCalls++;
        g_dpcContext = ctx.r4.u32;
        if (const uint32_t event = g_dpcEvent.load())
        {
            PPCContext call = ctx;
            call.r3.u64 = event;
            call.r4.u64 = 0;
            call.r5.u64 = 0;
            __imp__KeSetEvent(call, base);
        }
    }

    PPC_FUNC(TestTimerApc) // (ApcContext, TimerLow, TimerHigh)
    {
        g_apcCalls++;
        g_apcContext = ctx.r3.u32;
        g_apcArgument1 = ctx.r4.u32;
    }

    PPC_FUNC(TestKernelRoutine) // (Apc, &NormalRoutine, &NormalContext, &Argument1, &Argument2)
    {
        g_kernelRoutineCalls++;
        auto& mem = guest::g_memory;
        mem.Write32(ctx.r5.u32, mem.Read32(ctx.r5.u32) + 100); // NormalContext += 100
    }

    PPC_FUNC(TestNormalRoutine) // (NormalContext, Argument1, Argument2)
    {
        g_normalCalls++;
        g_normalContext = ctx.r3.u32;
    }

    kernel::DynamicExportRegistrar g_r1("kernel_test", 1, TestDpcRoutine);
    kernel::DynamicExportRegistrar g_r2("kernel_test", 2, TestTimerApc);
    kernel::DynamicExportRegistrar g_r3("kernel_test", 3, TestKernelRoutine);
    kernel::DynamicExportRegistrar g_r4("kernel_test", 4, TestNormalRoutine);

    struct Runner
    {
        PPCContext& ctx;
        uint8_t* base;
        int failures = 0;

        uint32_t Call(PPCFunc* f, std::initializer_list<uint64_t> args)
        {
            PPCContext call = ctx;
            PPCRegister* regs[] = { &call.r3, &call.r4, &call.r5, &call.r6, &call.r7, &call.r8, &call.r9, &call.r10 };
            size_t i = 0;
            for (uint64_t a : args)
                regs[i++]->u64 = a;
            f(call, base);
            return call.r3.u32;
        }

        void Check(bool ok, const std::string& what)
        {
            Log("Kernel test: {} {}", ok ? "ok  " : "FAIL", what);
            failures += !ok;
        }
    };

    uint32_t Alloc(uint32_t size)
    {
        const uint32_t p = kernel::CreateOwnedObject(size);
        memset(guest::g_memory.Translate(p), 0, size);
        return p;
    }

    // A relative timeout (ms) as the LARGE_INTEGER a pointer argument points to.
    uint32_t Timeout(int64_t ms)
    {
        const uint32_t p = Alloc(8);
        guest::g_memory.Write64(p, uint64_t(-ms * 10000));
        return p;
    }

    // ---- The avatar calls without an avatar system (kernel/xam_avatar.cpp) ----
    // Reads the console's profiles (kernel/users.h) and compares with them. With CB_KERNEL_TEST_WRITES=1 it also saves a
    // manifest in the profile signed in to user 0 (the run's data folder gets that GPD change, so use a scratch one).
    void AvatarTests(Runner& t)
    {
        auto& mem = guest::g_memory;
        constexpr uint32_t kIoPending = 0x3E5, kFailed = 0x65B, kNotFound = 0x80070002, kInvalidArg = 0x80070057,
            kNoSuchUser = 0x80070525, kNoAvatar = 0x80990001, kNoMore = 0x80070012, kNotImpl = 0x80004001;
        const uint32_t ov = Alloc(0x1C), meta = Alloc(1000 * 4), results = Alloc(64), xuids = Alloc(128), out = Alloc(16);
        auto fill = [&](uint32_t address, uint32_t size, uint8_t value) { std::memset(mem.Translate(address), value, size); };
        auto allBytes = [&](uint32_t address, uint32_t size, uint8_t value) {
            const uint8_t* p = mem.Translate(address);
            return std::all_of(p, p + size, [&](uint8_t b) { return b == value; });
        };
        // An overlapped call: the call returned ERROR_IO_PENDING and the structure holds ERROR_FUNCTION_FAILED (or 0)
        // and the HRESULT. The structure is cleared first so a stale completion cannot pass.
        auto asynchronous = [&](uint32_t pending, uint32_t hr) {
            return pending == kIoPending && mem.Read32(ov) == (int32_t(hr) < 0 ? kFailed : 0) && mem.Read32(ov + 0x18) == hr;
        };
        auto clear = [&] { fill(ov, 0x1C, 0); mem.Write32(ov, 0x55555555); mem.Write32(ov + 0x18, 0x55555555); };

        // A title that looks the exports up at run time (XexGetProcedureAddress) gets each of them.
        bool bound = true;
        for (uint16_t ordinal : { 1502, 1503, 1504, 1505, 1506, 1508, 1509, 1510, 1511, 1512, 1513, 1514, 1515, 1516, 1517, 1518, 1519 })
            bound = bound && kernel::BindDynamicExport("xam.xex", ordinal) != 0;
        t.Check(bound, "xam.xex ordinals 1502 ... 1519 (but 1507) resolve by ordinal");

        // The four placeholder ordinals (XAM's shared stub 0x818C18F8): E_NOTIMPL.
        t.Check(t.Call(__imp__xam_Ordinal_1509, { 1, 2, 3, 4 }) == kNotImpl && t.Call(__imp__xam_Ordinal_1510, { 1, 2, 3, 4 }) == kNotImpl &&
                    t.Call(__imp__xam_Ordinal_1516, { 1, 2, 3, 4 }) == kNotImpl && t.Call(__imp__xam_Ordinal_1517, { 1, 2, 3, 4 }) == kNotImpl,
                "xam ordinals 1509, 1510, 1516, 1517: E_NOTIMPL");

        // Assets: not found, synchronously and through the overlapped; the sizes come back 0.
        fill(out, 8, 0xFF);
        t.Check(t.Call(__imp__XamAvatarGetAssetsResultSize, { 0x1FFF, out, out + 4 }) == kNotFound &&
                    mem.Read32(out) == 0 && mem.Read32(out + 4) == 0,
                "XamAvatarGetAssetsResultSize: not found, both sizes 0");
        t.Check(t.Call(__imp__XamAvatarGetAssets, { meta, 0x1FFF, 0, 0x1000, out, 0 }) == kNotFound,
                "XamAvatarGetAssets (synchronous): not found");
        clear();
        t.Check(asynchronous(t.Call(__imp__XamAvatarGetAssets, { meta, 0x1FFF, 0, 0x1000, out, ov }), kNotFound),
                "XamAvatarGetAssets (overlapped, the sixth argument): ERROR_IO_PENDING, completed 0x65B / not found");
        t.Check(t.Call(__imp__XamAvatarGenerateMipMaps, { meta, 0, 0x1000, out, 0 }) == kNotFound &&
                    (clear(), asynchronous(t.Call(__imp__XamAvatarGenerateMipMaps, { meta, 0, 0x1000, out, ov }), kNotFound)),
                "XamAvatarGenerateMipMaps: not found, both ways");
        t.Check(t.Call(__imp__XamAvatarLoadAnimation, { meta, 0, 0, 0 }) == kNotFound &&
                    (clear(), asynchronous(t.Call(__imp__XamAvatarLoadAnimation, { meta, 0, 0, ov }), kNotFound)),
                "XamAvatarLoadAnimation: not found, both ways");

        // Enumerators: open, nothing in them, end.
        mem.Write32(out, 0x32);
        fill(meta, 1000, 0xAA);
        t.Check(t.Call(__imp__XamAvatarBeginEnumAssets, { 0, 0x32, 0x1FFFFFF, 1, 1, 0 }) == 0 &&
                    t.Call(__imp__XamAvatarEnumAssets, { meta, out, 0 }) == 0 && mem.Read32(out) == 0 && allBytes(meta, 1000, 0xAA) &&
                    t.Call(__imp__XamAvatarEndEnumAssets, { 0 }) == 0,
                "XamAvatarBeginEnumAssets / EnumAssets / EndEnumAssets: S_OK, *Count 0, buffer untouched");
        mem.Write32(out, 0x32);
        clear();
        const bool begun = asynchronous(t.Call(__imp__XamAvatarBeginEnumAssets, { 0, 0x32, 0x1FFFFFF, 1, 1, ov }), 0);
        clear();
        const bool listed = asynchronous(t.Call(__imp__XamAvatarEnumAssets, { meta, out, ov }), 0) && mem.Read32(out) == 0;
        clear();
        t.Check(begun && listed && asynchronous(t.Call(__imp__XamAvatarEndEnumAssets, { ov }), 0),
                "the enumerator through an overlapped: each call completed with 0");

        // Random avatars: empty manifests, not found; an absurd count is refused.
        fill(meta, 4000, 0xAA);
        t.Check(t.Call(__imp__XamAvatarGetMetadataRandom, { 3, 3, meta, 0 }) == kNotFound && allBytes(meta, 3000, 0) &&
                    allBytes(meta + 3000, 1000, 0xAA),
                "XamAvatarGetMetadataRandom: 3 manifests zeroed (the next 1000 bytes left alone), not found");
        clear();
        t.Check(t.Call(__imp__XamAvatarGetMetadataRandom, { 3, 5000, meta, 0 }) == kInvalidArg &&
                    asynchronous(t.Call(__imp__XamAvatarGetMetadataRandom, { 3, 1, meta, ov }), kNotFound),
                "XamAvatarGetMetadataRandom: 5000 is E_INVALIDARG; one through an overlapped: not found");

        // The local user: argument errors, nobody signed in at user 3 (when it is so), and the profile's manifest.
        t.Check(t.Call(__imp__XamAvatarGetManifestLocalUser, { 4, meta, 0 }) == kInvalidArg &&
                    t.Call(__imp__XamAvatarGetManifestLocalUser, { 0, 0, 0 }) == kInvalidArg,
                "XamAvatarGetManifestLocalUser: user 4 or no buffer is E_INVALIDARG");
        if (!kernel::users::SignedIn(3))
        {
            clear();
            t.Check(t.Call(__imp__XamAvatarGetManifestLocalUser, { 3, meta, 0 }) == kNoSuchUser &&
                        asynchronous(t.Call(__imp__XamAvatarGetManifestLocalUser, { 3, meta, ov }), kNoSuchUser),
                    "XamAvatarGetManifestLocalUser: nobody signed in at user 3: ERROR_NO_SUCH_USER, both ways");
        }
        const char* writes = std::getenv("CB_KERNEL_TEST_WRITES");
        const bool writable = writes && writes[0] == '1';
        // A test that may change the data folder also signs the first profile in (the sign-ins are this process's only).
        if (writable && !kernel::users::SignedIn(0) && !kernel::users::Profiles().empty())
            kernel::users::SignIn(0, 0);
        const auto user0 = kernel::users::SignedIn(0);
        if (!user0)
            Log("Kernel test: nobody is signed in to user 0: the local manifest checks are skipped");
        else
        {
            const auto stored = kernel::profile::ReadSetting(user0->xuid, 0xFFFE07D1, 0x63E80044);
            const bool has = stored && stored->extended.size() >= 1000;
            fill(meta, 1000, 0xAA);
            const uint32_t sync = t.Call(__imp__XamAvatarGetManifestLocalUser, { 0, meta, 0 });
            t.Check(has ? sync == 0 && std::memcmp(mem.Translate(meta), stored->extended.data(), 1000) == 0
                        : sync == kNoAvatar && allBytes(meta, 1000, 0),
                    has ? "XamAvatarGetManifestLocalUser: the signed-in profile's stored manifest, S_OK"
                        : "XamAvatarGetManifestLocalUser: a profile without an avatar: zeroed bytes and 0x80990001");
            fill(meta, 1000, 0xAA);
            clear();
            t.Check(asynchronous(t.Call(__imp__XamAvatarGetManifestLocalUser, { 0, meta, ov }), has ? 0 : kNoAvatar),
                    "XamAvatarGetManifestLocalUser through an overlapped: completes the same");

            // ByXuid's core (the import itself needs the executable's privilege 0x1D, which a test run does not have):
            // the signed-in profile, then strangers (a remote XUID, zero) come back empty with 0x80990001.
            mem.Write64(xuids, user0->xuid);
            mem.Write64(xuids + 8, 0x0009000012345678ull); // an Xbox LIVE XUID no local profile has
            mem.Write64(xuids + 16, 0);
            fill(meta, 3000, 0xAA);
            fill(results, 12, 0xFF);
            t.Check(kernel::avatar::ManifestsByXuid(3, xuids, results, meta) == 0 &&
                        mem.Read32(results) == (has ? 0 : kNoAvatar) && mem.Read32(results + 4) == kNoAvatar &&
                        mem.Read32(results + 8) == kNoAvatar && allBytes(meta + 1000, 2000, 0) &&
                        (has ? std::memcmp(mem.Translate(meta), stored->extended.data(), 1000) == 0 : allBytes(meta, 1000, 0)),
                    "XamAvatarGetManifestsByXuid: a local profile gives its manifest, other players come back empty and not found");
            t.Check(kernel::avatar::ManifestsByXuid(0, xuids, results, meta) == kInvalidArg &&
                        kernel::avatar::ManifestsByXuid(17, xuids, results, meta) == kInvalidArg &&
                        kernel::avatar::ManifestsByXuid(1, 0, results, meta) == kInvalidArg,
                    "XamAvatarGetManifestsByXuid: a count of 0 or 17 and a null array are E_INVALIDARG");
            clear();
            t.Check(t.Call(__imp__XamAvatarGetManifestsByXuid, { 0, 1, xuids, results, meta, ov }) == 0 && mem.Read32(ov) == 0x55555555,
                    "XamAvatarGetManifestsByXuid without the privilege: nothing done, 0, the overlapped untouched (as XAM)");

            if (writable)
            {
                // SetManifest, then the manifest reads back from the profile (and the profile's GPD holds it).
                for (uint32_t i = 0; i < 1000; i++)
                    mem.Write8(meta + i, uint8_t(i * 7 + 1));
                t.Check(t.Call(__imp__XamAvatarSetManifest, { 0, meta, 0 }) == 0, "XamAvatarSetManifest: S_OK");
                fill(meta + 1000, 1000, 0xAA);
                t.Check(t.Call(__imp__XamAvatarGetManifestLocalUser, { 0, meta + 1000, 0 }) == 0 &&
                            std::memcmp(mem.Translate(meta), mem.Translate(meta + 1000), 1000) == 0,
                        "XamAvatarGetManifestLocalUser reads back what XamAvatarSetManifest stored");
                clear();
                t.Check(asynchronous(t.Call(__imp__XamAvatarSetManifest, { 0, meta, ov }), 0) &&
                            t.Call(__imp__XamAvatarSetManifest, { 9, meta, 0 }) == kInvalidArg &&
                            (kernel::users::SignedIn(3) || t.Call(__imp__XamAvatarSetManifest, { 3, meta, 0 }) == kNoSuchUser),
                        "XamAvatarSetManifest: through an overlapped; user 9 E_INVALIDARG, nobody at user 3 ERROR_NO_SUCH_USER");
                // ByXuid now finds the manifest too.
                fill(meta + 1000, 1000, 0xAA);
                mem.Write64(xuids, user0->xuid);
                t.Check(kernel::avatar::ManifestsByXuid(1, xuids, results, meta + 1000) == 0 && mem.Read32(results) == 0 &&
                            std::memcmp(mem.Translate(meta), mem.Translate(meta + 1000), 1000) == 0,
                        "XamAvatarGetManifestsByXuid: the manifest just saved");
            }
        }

        // Signed-out profiles: the count is the profiles nobody is signed in with; each index gives a manifest or the
        // no-avatar result, an index past the end 0x80070012.
        uint32_t expected = 0;
        for (const auto& profile : kernel::users::Profiles())
            expected += !kernel::users::UserOfXuid(profile.xuid);
        mem.Write32(out, 0xFFFF);
        t.Check(t.Call(__imp__XamAvatarGetMetadataSignedOutProfileCount, { out, 0 }) == 0 && mem.Read32(out) == expected,
                std::format("XamAvatarGetMetadataSignedOutProfileCount: {} signed-out profiles", expected));
        mem.Write32(out, 0xFFFF);
        clear();
        t.Check(asynchronous(t.Call(__imp__XamAvatarGetMetadataSignedOutProfileCount, { out, ov }), 0) && mem.Read32(out) == expected &&
                    t.Call(__imp__XamAvatarGetMetadataSignedOutProfileCount, { 0, 0 }) == kInvalidArg,
                "XamAvatarGetMetadataSignedOutProfileCount: through an overlapped; no pointer is E_INVALIDARG");
        bool consistent = true;
        for (uint32_t i = 0; i < expected; i++)
        {
            fill(meta, 1000, 0xAA);
            const uint32_t hr = t.Call(__imp__XamAvatarGetMetadataSignedOutProfile, { i, meta, 0 });
            consistent = consistent && (hr == 0 || (hr == kNoAvatar && allBytes(meta, 1000, 0)));
        }
        fill(meta, 1000, 0xAA);
        const bool pastEnd = t.Call(__imp__XamAvatarGetMetadataSignedOutProfile, { expected, meta, 0 }) == kNoMore &&
                allBytes(meta, 1000, 0xAA);
        clear();
        t.Check(consistent && pastEnd &&
                    asynchronous(t.Call(__imp__XamAvatarGetMetadataSignedOutProfile, { expected, meta, ov }), kNoMore) &&
                    t.Call(__imp__XamAvatarGetMetadataSignedOutProfile, { 0, 0, 0 }) == kInvalidArg,
                "XamAvatarGetMetadataSignedOutProfile: each index S_OK or no-avatar (zeroed), past the count 0x80070012, no buffer E_INVALIDARG");
    }

    // The checks that need nothing of the dashboard (no XAM data, profiles or flash): what a title's own program can run
    // (CB_KERNEL_TEST=2), after the recompiled-title gaps they cover: interlocked lists, XMP, a new thread's stack.
    // Two saves at once with the same root name (Gears of War 3): the second waits for the first to be closed. Writes a
    // save in the data folder, so only with CB_KERNEL_TEST_WRITES=1, and deletes it again.
    void SavesAtOnceTests(Runner& t)
    {
        const char* writes = std::getenv("CB_KERNEL_TEST_WRITES");
        if (!(writes && writes[0] == '1') || !kernel::users::SignedIn(0))
        {
            Log("Kernel test: two saves at once: skipped (CB_KERNEL_TEST_WRITES=1 and somebody signed in to user 0)");
            return;
        }
        auto& mem = guest::g_memory;
        constexpr uint32_t kIoPending = 0x3E5, kAlreadyExists = 0xB7, kCreateAlways = 2;
        const uint32_t root = Alloc(16), first = Alloc(0x134), second = Alloc(0x134), ov1 = Alloc(0x1C), ov2 = Alloc(0x1C);
        std::memcpy(mem.Translate(root), "cbtest", 7);
        const auto content = [&](uint32_t at, const char* name) {
            mem.Write32(at, 1);         // the hard drive
            mem.Write32(at + 4, 1);     // a saved game
            mem.Write16(at + 8, 'T');
            std::memcpy(mem.Translate(at + 0x108), name, std::strlen(name) + 1);
        };
        content(first, "cbtest1");
        content(second, "cbtest2");
        const auto create = [&](uint32_t data, uint32_t ov) {
            return t.Call(__imp__XamContentCreate, { 0, root, data, kCreateAlways, 0, 0, ov });
        };
        t.Check(create(first, ov1) == kIoPending && mem.Read32(ov1) == 0, "XamContentCreate: the first save is open");
        t.Check(create(second, ov2) == kIoPending && mem.Read32(ov2) == kIoPending,
                "XamContentCreate: a second one with its root name stays pending");
        t.Check(create(second, 0) == kAlreadyExists, "XamContentCreate: without an overlapped it is ERROR_ALREADY_EXISTS");
        t.Check(t.Call(__imp__XamContentClose, { root, 0 }) == 0 && mem.Read32(ov2) == 0,
                "XamContentClose of the first save opens the waiting one");
        t.Check(t.Call(__imp__XamContentClose, { root, 0 }) == 0 && t.Call(__imp__XamContentClose, { root, 0 }) != 0,
                "XamContentClose closes the second, and nothing is open afterwards");
        t.Check(t.Call(__imp__XamContentDelete, { 0, first, 0 }) == 0 && t.Call(__imp__XamContentDelete, { 0, second, 0 }) == 0,
                "XamContentDelete: both saves were there");
    }

    // The messages that ask about a session (kernel/xam_session.h).
    void SessionTests(Runner& t)
    {
        auto& mem = guest::g_memory;
        constexpr uint32_t kXgi = 0xFB, kInsufficientBuffer = 0x8007007A;
        const uint32_t object = Alloc(4), info = Alloc(0x3C), nonce = Alloc(8), users = Alloc(8), slots = Alloc(8), args = Alloc(0x40);
        const uint32_t size = Alloc(4), details = Alloc(0x100);
        const auto send = [&](uint32_t message, std::initializer_list<uint32_t> words) {
            uint32_t at = args;
            for (const uint32_t w : words)
                mem.Write32(at, w), at += 4;
            return t.Call(__imp__XMsgInProcessCall, { kXgi, message, args, uint32_t(words.size() * 4) });
        };
        // XContentQueryVolumeDeviceType: the title's own files, and a root that was never opened.
        const uint32_t query = Alloc(0x4C), type = Alloc(4);
        const auto deviceType = [&](const char* root) {
            std::memset(mem.Translate(query), 0, 0x4C);
            std::strcpy(reinterpret_cast<char*>(mem.Translate(query)), root);
            mem.Write32(query + 0x44, type);
            mem.Write32(type, 0);
            return t.Call(__imp__XMsgInProcessCall, { 0xFE, 0x20021, query, 0x4C });
        };
        const uint32_t own = Settings().deploymentType == 0 ? 4 : 1;
        t.Check(deviceType("D") == 0 && mem.Read32(type) == own && deviceType("game:") == 0 && mem.Read32(type) == own,
                "XContentQueryVolumeDeviceType: the title's own drive");
        t.Check(deviceType("nosuchroot") == 0x80070003 && mem.Read32(type) == 0, "XContentQueryVolumeDeviceType: an unknown root");
        t.Check(send(0xB0010, { object, 1, 4, 2, 0, info, nonce }) == 0, "XSessionCreate: 4 public and 2 private slots");
        mem.Write32(slots, 1);
        t.Check(send(0xB0012, { object, 1, 0, users, slots }) == 0, "XSessionJoin: user 0 in a private slot");
        mem.Write32(size, 0);
        t.Check(send(0xB001D, { object, size, 0 }) == kInsufficientBuffer && mem.Read32(size) == 0x90,
                "XSessionGetDetails: the size for one member");
        t.Check(send(0xB001D, { object, size, details }) == 0 && mem.Read32(details + 0x10) == 4 && mem.Read32(details + 0x18) == 4 &&
                    mem.Read32(details + 0x14) == 2 && mem.Read32(details + 0x1C) == 1 && mem.Read32(details + 0x20) == 1 &&
                    mem.Read32(details + 0x24) == 1 && mem.Read64(details + 0x30) == mem.Read64(nonce) &&
                    std::memcmp(mem.Translate(details + 0x38), mem.Translate(info), 0x3C) == 0 &&
                    mem.Read32(details + 0x7C) == details + 0x80 && mem.Read32(details + 0x88) == 0 && mem.Read32(details + 0x8C) == 1,
                "XSessionGetDetails: slots, nonce, session and member");
        // Two remote players join too, and the session is registered for arbitration.
        const uint32_t remote = Alloc(16), results = Alloc(0xE08);
        mem.Write64(remote, 0x0009000012345678ull);
        mem.Write64(remote + 8, 0x0009000087654321ull);
        mem.Write32(slots, 0);
        t.Check(send(0xB0012, { object, 2, remote, 0, slots }) == 0, "XSessionJoin: two remote players");
        t.Check(send(0xB001A, { object, 0, mem.Read32(nonce), mem.Read32(nonce + 4), 300, 0x40, results, 0 }) == kInsufficientBuffer,
                "XSessionArbitrationRegister: a buffer that is too small");
        t.Check(send(0xB001A, { object, 0, mem.Read32(nonce), mem.Read32(nonce + 4), 300, 0xE08, results, 0 }) == 0 &&
                    mem.Read32(results) == 3 && mem.Read32(results + 4) == results + 8 && mem.Read32(results + 0x10) == 1 &&
                    mem.Read32(results + 0x14) == 1 && mem.Read32(results + 0x18) == results + 0x50 &&
                    mem.Read64(results + 0x50) == mem.Read64(results + 8) && mem.Read64(results + 0x20) == 0x0009000012345678ull &&
                    mem.Read64(mem.Read32(results + 0x38 + 0x10)) == 0x0009000087654321ull,
                "XSessionArbitrationRegister: three consoles with a player each");
        t.Check(send(0xB0011, { object }) == 0 && send(0xB001D, { object, size, details }) == 0x80070057,
                "XSessionDelete: the session is unknown afterwards");
    }

    void RunTitleHostChecks(Runner& t)
    {
        SavesAtOnceTests(t);
        SessionTests(t);
        auto& mem = guest::g_memory;
        PPCContext& ctx = t.ctx;
        t.Check(audio::TestApuKicksAtOnce() == 0, "sound decoder kicks from four threads at once are done when the store returns");
        // KTHREAD's flag for SetThreadPriorityBoost.
        const uint32_t boostThread = Alloc(kernel::kthread::kSize);
        t.Check(t.Call(__imp__KeSetDisableBoostThread, { boostThread, 1 }) == 0 &&
                    t.Call(__imp__KeSetDisableBoostThread, { boostThread, 0 }) == 1,
                "KeSetDisableBoostThread returns the previous setting");
        // A file's index (GetFileInformationByHandle): the same for two handles, whatever the case of the name. The title's own folder.
        {
            const uint32_t handle = Alloc(4), iosb = Alloc(8), info = Alloc(8);
            auto open = [&](const char* path) {
                const uint32_t text = Alloc(64), ansi = Alloc(8), oa = Alloc(12);
                memcpy(mem.Translate(text), path, strlen(path) + 1);
                t.Call(__imp__RtlInitAnsiString, { ansi, text });
                mem.Write32(oa + 4, ansi);
                mem.Write32(oa + 8, 0x40);
                return t.Call(__imp__NtOpenFile, { handle, 0x80100000, oa, iosb, 1, 0x21 }) == 0 ? mem.Read32(handle) : 0;
            };
            const uint32_t one = open("game:\\"), two = open("GAME:\\");
            const bool first = one != 0 && t.Call(__imp__NtQueryInformationFile, { one, iosb, info, 8, 6 }) == 0 && mem.Read32(iosb + 4) == 8;
            const uint64_t index = mem.Read64(info);
            t.Check(first && index != 0 && two != 0 && t.Call(__imp__NtQueryInformationFile, { two, iosb, info, 8, 6 }) == 0 &&
                        mem.Read64(info) == index,
                    "NtQueryInformationFile class 6: one index for two handles to a file");
            t.Call(__imp__NtClose, { one });
            t.Call(__imp__NtClose, { two });
        }
        // Interlocked lists: LIFO order, depth, the header's Next/Depth/Sequence words, an empty pop, a flush.
        const uint32_t list = Alloc(8), entries = Alloc(0x30);
        t.Check(t.Call(__imp__InterlockedPopEntrySList, { list }) == 0, "InterlockedPopEntrySList on an empty list: NULL");
        for (uint32_t i = 0; i < 3; i++)
            t.Check(t.Call(__imp__InterlockedPushEntrySList, { list, entries + i * 16 }) == (i ? entries + (i - 1) * 16 : 0),
                    std::format("InterlockedPushEntrySList #{} returns the previous first entry", i));
        t.Check(t.Call(__imp__QueryDepthSList, { list }) == 3 && mem.Read32(list) == entries + 32 && mem.Read16(list + 6) == 3,
                "the header: Next is the last pushed, Depth 3, Sequence 3");
        t.Check(t.Call(__imp__InterlockedPopEntrySList, { list }) == entries + 32 && mem.Read32(list) == entries + 16 &&
                    t.Call(__imp__QueryDepthSList, { list }) == 2,
                "InterlockedPopEntrySList returns the last pushed and links to the one before");
        t.Check(t.Call(__imp__InterlockedFlushSList, { list }) == entries + 16 && mem.Read32(list) == 0 &&
                    t.Call(__imp__QueryDepthSList, { list }) == 0,
                "InterlockedFlushSList returns the chain and empties the list");
        constexpr uint32_t kNodes = 64;
        const uint32_t nodes = Alloc(kNodes * 16);
        for (uint32_t i = 0; i < kNodes; i++)
            t.Call(__imp__InterlockedPushEntrySList, { list, nodes + i * 16 });
        uint32_t drained = 0;
        for (uint32_t node; (node = t.Call(__imp__InterlockedPopEntrySList, { list })) != 0; drained++)
            if (node != nodes + (kNodes - 1 - drained) * 16)
                break;
        t.Check(drained == kNodes && t.Call(__imp__QueryDepthSList, { list }) == 0, "64 pushes pop in reverse order, then the list is empty");

        // XMP: a title playlist with songs (Marble Blast Ultra, Tempest), then play, volume and status.
        const uint32_t storage = Alloc(0x88 + 2 * 0x3DC), songs = Alloc(72), handles = Alloc(8), phPlaylist = Alloc(4);
        const uint32_t args = Alloc(36);
        const uint32_t words[9] = { 2, storage, 0x88 + 2 * 0x3DC, songs, 2, 0, 0, handles, phPlaylist };
        for (uint32_t i = 0; i < 9; i++)
            mem.Write32(args + i * 4, words[i]);
        t.Check(kernel::xmp::Dispatch(0x7000D, args, 36) == std::optional<uint32_t>(0) && mem.Read32(phPlaylist) == storage &&
                    mem.Read32(handles) != 0 && mem.Read32(handles) != mem.Read32(handles + 4),
                "XMPCreateTitlePlaylist with songs: a playlist handle and a handle per song");
        const uint32_t play = Alloc(12);
        mem.Write32(play, 2);
        mem.Write32(play + 4, storage);
        mem.Write32(play + 8, 0);
        t.Check(kernel::xmp::Dispatch(0x70002, play, 12) == std::optional<uint32_t>(0), "XMPPlayTitlePlaylist on that playlist: S_OK");
        mem.Write32(play + 4, storage + 0x1000);
        t.Check(kernel::xmp::Dispatch(0x70002, play, 12) == std::optional<uint32_t>(0x80070490), "on an unknown playlist: not found");
        const uint32_t volume = Alloc(8), volumeOut = Alloc(4);
        mem.Write32(volume, 2);
        mem.Write32(volume + 4, 0x3F000000);
        kernel::xmp::Dispatch(0x7000C, volume, 8);
        mem.Write32(volume + 4, volumeOut);
        t.Check(kernel::xmp::Dispatch(0x7000B, volume, 8) == std::optional<uint32_t>(0) && mem.Read32(volumeOut) == 0x3F000000,
                "XMPSetVolume then XMPGetVolume: 0.5");

        // The stack of a new thread starts below its top (a thread function stores into its caller's frame).
        t.Check(ctx.r1.u32 <= kernel::CurrentThread()->stackBase - kernel::kInitialStackOffset,
                "a guest thread's stack pointer starts below the top of its stack");

        t.Call(__imp__MmSetAddressProtect, { 0x40000000, 0x1000, 4 });
    }

    int Run(PPCContext& ctx, uint8_t* base)
    {
        Runner t{ ctx, base };
        auto& mem = guest::g_memory;
        const uint32_t dpcRoutine = kernel::BindDynamicExport("kernel_test", 1);
        const uint32_t timerApc = kernel::BindDynamicExport("kernel_test", 2);
        const uint32_t kernelRoutine = kernel::BindDynamicExport("kernel_test", 3);
        const uint32_t normalRoutine = kernel::BindDynamicExport("kernel_test", 4);
        constexpr uint32_t kStatusUserApc = 0xC0, kStatusTimeout = 0x102;

        // KeInitializeEvent + KeInitializeTimerEx + KeSetTimerEx with a DPC: the timer signals, the DPC runs.
        const uint32_t event = Alloc(0x10), timer = Alloc(0x28), dpc = Alloc(0x1C);
        t.Call(__imp__KeInitializeEvent, { event, 1, 0 });
        t.Call(__imp__KeInitializeTimerEx, { timer, 0, 0 });
        t.Call(__imp__KeInitializeDpc, { dpc, dpcRoutine, 0x1234 });
        g_dpcEvent = event;
        auto started = Clock::now();
        t.Check(t.Call(__imp__KeSetTimerEx, { timer, uint64_t(-20 * 10000), 0, dpc }) == 0, "KeSetTimerEx on an idle timer returns FALSE");
        const uint32_t waitTimer = t.Call(__imp__KeWaitForSingleObject, { timer, 0, 0, 0, Timeout(1000) });
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - started).count();
        t.Check(waitTimer == 0 && ms >= 15 && ms < 500, std::format("the timer signals after its due time ({:.1f} ms)", ms));
        const uint32_t waitEvent = t.Call(__imp__KeWaitForSingleObject, { event, 0, 0, 0, Timeout(1000) });
        t.Check(waitEvent == 0 && g_dpcCalls == 1 && g_dpcContext == 0x1234, "its DPC ran once with its context and set the event");

        // KeCancelTimer: TRUE while set, FALSE after.
        t.Call(__imp__KeSetTimerEx, { timer, uint64_t(-5000 * 10000), 0, 0 });
        t.Check(t.Call(__imp__KeCancelTimer, { timer }) == 1 && t.Call(__imp__KeCancelTimer, { timer }) == 0,
                "KeCancelTimer: TRUE when set, then FALSE");
        t.Check(t.Call(__imp__KeWaitForSingleObject, { timer, 0, 0, 0, Timeout(50) }) == kStatusTimeout,
                "a cancelled timer does not signal");

        // Periodic: 10 ms period over ~200 ms.
        g_dpcEvent = 0;
        g_dpcCalls = 0;
        t.Call(__imp__KeSetTimerEx, { timer, uint64_t(-10 * 10000), 10, dpc });
        std::this_thread::sleep_for(std::chrono::milliseconds(205));
        t.Call(__imp__KeCancelTimer, { timer });
        const int periodic = g_dpcCalls;
        t.Check(periodic >= 15 && periodic <= 21, std::format("a 10 ms periodic timer's DPC ran {} times in ~205 ms", periodic));

        // NtSetTimerEx with an APC routine: delivered at the next alertable user-mode wait.
        const uint32_t handlePtr = Alloc(4);
        t.Check(t.Call(__imp__NtCreateTimer, { handlePtr, 0, 0 }) == 0, "NtCreateTimer");
        const uint32_t handle = mem.Read32(handlePtr);
        t.Call(__imp__NtSetTimerEx, { handle, Timeout(10), timerApc, 1, 0x55, 0, 0, 0 });
        const uint32_t delay = t.Call(__imp__KeDelayExecutionThread, { 1, 1, Timeout(2000) });
        t.Check(delay == kStatusUserApc && g_apcCalls == 1 && g_apcContext == 0x55 && g_apcArgument1 != 0,
                std::format("the timer's APC ends an alertable wait (status {:X}, calls {}, context {:X})", delay,
                            g_apcCalls.load(), g_apcContext.load()));
        t.Call(__imp__NtClose, { handle });

        // KeInitializeApc / KeInsertQueueApc (user mode): kernel routine, then normal routine with its result.
        const uint32_t apc = Alloc(0x28);
        const uint32_t self = kernel::CurrentThread()->threadObject;
        t.Call(__imp__KeInitializeApc, { apc, self, kernelRoutine, 0, normalRoutine, 1, 7 });
        t.Check(mem.Read32(apc + 4) == self, "KAPC.Thread at +4");
        t.Check(t.Call(__imp__KeInsertQueueApc, { apc, 1, 2, 0 }) == 1, "KeInsertQueueApc: TRUE");
        t.Check(t.Call(__imp__KeInsertQueueApc, { apc, 1, 2, 0 }) == 0, "KeInsertQueueApc again while queued: FALSE");
        const uint32_t delay2 = t.Call(__imp__KeDelayExecutionThread, { 1, 1, Timeout(1000) });
        t.Check(delay2 == kStatusUserApc && g_kernelRoutineCalls == 1 && g_normalCalls == 1 && g_normalContext == 107,
                std::format("alertable wait runs the kernel routine, then the normal routine with its context (status {:X}, "
                            "context {})", delay2, g_normalContext.load()));
        t.Check(t.Call(__imp__KeInsertQueueApc, { apc, 1, 2, 0 }) == 1, "after delivery the KAPC can be queued again");
        t.Call(__imp__KeDelayExecutionThread, { 1, 1, Timeout(1000) });

        // Mutants: owned at creation, recursive acquisition, release by a non-owner.
        t.Check(t.Call(__imp__NtCreateMutant, { handlePtr, 0, 1 }) == 0, "NtCreateMutant (initially owned)");
        const uint32_t mutant = mem.Read32(handlePtr);
        t.Check(t.Call(__imp__NtWaitForSingleObjectEx, { mutant, 1, 0, Timeout(100) }) == 0, "the owner acquires it again");
        const uint32_t previousPtr = Alloc(4);
        t.Check(t.Call(__imp__NtReleaseMutant, { mutant, previousPtr }) == 0 && int32_t(mem.Read32(previousPtr)) == -1,
                "first release: previous count -1");
        t.Check(t.Call(__imp__NtReleaseMutant, { mutant, previousPtr }) == 0 && int32_t(mem.Read32(previousPtr)) == 0,
                "second release frees it (previous 0)");
        t.Check(t.Call(__imp__NtReleaseMutant, { mutant, 0 }) == 0xC0000046, "a release by a non-owner: STATUS_MUTANT_NOT_OWNED");
        t.Check(t.Call(__imp__NtWaitForSingleObjectEx, { mutant, 1, 0, Timeout(100) }) == 0, "a free mutant is acquired");
        t.Call(__imp__NtReleaseMutant, { mutant, 0 });
        t.Call(__imp__NtClose, { mutant });

        // ---- Crypto (published test vectors) ----
        auto bytes = [&](const char* hex) {
            const uint32_t n = uint32_t(strlen(hex) / 2), p = Alloc(n + 16);
            for (uint32_t i = 0; i < n; i++)
                mem.Write8(p + i, uint8_t(std::stoul(std::string(hex + i * 2, 2), nullptr, 16)));
            return p;
        };
        auto hexOf = [&](uint32_t p, uint32_t n) {
            std::string out;
            for (uint32_t i = 0; i < n; i++)
                out += std::format("{:02x}", mem.Read8(p + i));
            return out;
        };
        const uint32_t out = Alloc(64), state = Alloc(0x200);
        const uint32_t abc = bytes("616263");
        t.Call(__imp__XeCryptMd5, { abc, 1, abc + 1, 2, 0, 0, out, 16 });
        t.Check(hexOf(out, 16) == "900150983cd24fb0d6963f7d28e17f72", "XeCryptMd5(\"abc\") (RFC 1321)");
        t.Call(__imp__XeCryptMd5Init, { state });
        t.Call(__imp__XeCryptMd5Update, { state, abc, 3 });
        t.Call(__imp__XeCryptMd5Final, { state, out, 16 });
        t.Check(hexOf(out, 16) == "900150983cd24fb0d6963f7d28e17f72", "XeCryptMd5Init / Update / Final");
        const uint32_t hmacKey = bytes("0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b"), hiThere = bytes("4869205468657265");
        t.Call(__imp__XeCryptHmacMd5Init, { state, hmacKey, 16 });
        t.Call(__imp__XeCryptHmacMd5Update, { state, hiThere, 8 });
        t.Call(__imp__XeCryptHmacMd5Final, { state, out, 16 });
        t.Check(hexOf(out, 16) == "9294727a3638bb1c13f48ef8158bfc9d", "HMAC-MD5 (RFC 2104 test 1)");

        const uint32_t parityIn = bytes("000103fe"), parityOut = Alloc(4);
        t.Call(__imp__XeCryptDesParity, { parityIn, 4, parityOut });
        t.Check(hexOf(parityOut, 4) == "010102fe", std::format("XeCryptDesParity ({})", hexOf(parityOut, 4)));
        const uint32_t desKey = bytes("133457799bbcdff1"), desPlain = bytes("0123456789abcdef");
        t.Call(__imp__XeCryptDesKey, { state, desKey });
        t.Call(__imp__XeCryptDesEcb, { state, desPlain, out, 1 });
        t.Check(hexOf(out, 8) == "85e813540f0ab405", "XeCryptDesEcb encrypt (the classic DES example)");
        t.Call(__imp__XeCryptDesEcb, { state, out, out + 8, 0 });
        t.Check(hexOf(out + 8, 8) == "0123456789abcdef", "XeCryptDesEcb decrypt");
        const uint32_t des3Key = bytes("133457799bbcdff1133457799bbcdff1133457799bbcdff1"), feed = Alloc(16);
        t.Call(__imp__XeCryptDes3Key, { state, des3Key });
        t.Call(__imp__XeCryptDes3Cbc, { state, desPlain, 8, out, feed, 1 });
        t.Check(hexOf(out, 8) == "85e813540f0ab405" && hexOf(feed, 8) == "85e813540f0ab405",
                "XeCryptDes3Cbc with three equal keys = DES; the feed holds the last block");

        const uint32_t aesKey = bytes("000102030405060708090a0b0c0d0e0f"), aesPlain = bytes("00112233445566778899aabbccddeeff");
        t.Call(__imp__XeCryptAesKey, { state, aesKey });
        for (int i = 0; i < 16; i++)
            mem.Write8(feed + i, 0);
        t.Call(__imp__XeCryptAesCbc, { state, aesPlain, 16, out, feed, 1 });
        t.Check(hexOf(out, 16) == "69c4e0d86a7b0430d8cdb78070b4c55a", "XeCryptAesCbc encrypt (FIPS-197 C.1)");
        for (int i = 0; i < 16; i++)
            mem.Write8(feed + i, 0);
        t.Call(__imp__XeCryptAesCbc, { state, out, 16, out + 16, feed, 0 });
        t.Check(hexOf(out + 16, 16) == "00112233445566778899aabbccddeeff", "XeCryptAesCbc decrypt");
        t.Call(__imp__XeCryptAesKey, { state, bytes("2b7e151628aed2a6abf7158809cf4f3c") });
        t.Check(hexOf(state + 0xA0, 16) == "d014f9a8c9ee2589e13f0cc8b6630ca6" && hexOf(state + 0xB0, 16) == hexOf(state + 0xA0, 16),
                "XeCryptAesKey: round key 10 (FIPS-197 A.1) and the inverse schedule starting with it");

        const uint32_t swapIn = bytes("0102030405060708"), swapOut = Alloc(8);
        t.Call(__imp__XeCryptBnQw_SwapDwQwLeBe, { swapIn, swapOut, 1 });
        t.Check(hexOf(swapOut, 8) == "0807060504030201", "XeCryptBnQw_SwapDwQwLeBe");
        // A 512-bit modulus 2^511 + 1 (8 qwords, least significant first, each big-endian), 2^3 = 8.
        const uint32_t rsa = Alloc(0x10 + 64), rsaIn = Alloc(64), rsaOut = Alloc(64);
        mem.Write32(rsa, 8);
        mem.Write32(rsa + 4, 3);
        mem.Write64(rsa + 0x10, 1);
        mem.Write64(rsa + 0x10 + 7 * 8, 0x8000000000000000ull);
        mem.Write64(rsaIn, 2);
        const uint32_t rsaOk = t.Call(__imp__XeCryptBnQwNeRsaPubCrypt, { rsaIn, rsaOut, rsa });
        bool high = true;
        for (int i = 1; i < 8; i++)
            high &= mem.Read64(rsaOut + i * 8) == 0;
        t.Check(rsaOk == 1 && mem.Read64(rsaOut) == 8 && high, "XeCryptBnQwNeRsaPubCrypt: 2^3 mod (2^511 + 1) = 8");

        // ---- Strings, objects, memory, volumes ----
        auto cstr = [&](const std::string& text) {
            const uint32_t p = Alloc(uint32_t(text.size()) + 1);
            std::memcpy(mem.Translate(p), text.data(), text.size());
            return p;
        };
        auto wstr = [&](const std::u16string& text) {
            const uint32_t p = Alloc(uint32_t(text.size() * 2) + 2);
            for (size_t i = 0; i < text.size(); i++)
                mem.Write16(p + uint32_t(i * 2), text[i]);
            return p;
        };
        const uint32_t hello = cstr("Hello"), help = cstr("HELP");
        t.Check(int32_t(t.Call(__imp__RtlCompareStringN, { hello, 3, help, 3, 1 })) == 0, "RtlCompareStringN: \"Hel\" = \"HEL\" ignoring case");
        t.Check(int32_t(t.Call(__imp__RtlCompareStringN, { hello, 5, help, 4, 1 })) == int32_t('L') - int32_t('P'),
                "RtlCompareStringN: the first difference (L - P)");
        t.Check(int32_t(t.Call(__imp__RtlCompareStringN, { hello, 3, help, 3, 0 })) > 0, "RtlCompareStringN: case-sensitive 'e' > 'E'");
        t.Check(int32_t(t.Call(__imp__RtlCompareStringN, { hello, 0xFFFF, hello, 4, 0 })) == 1, "RtlCompareStringN: 0xFFFF = up to the zero");
        const uint32_t w1 = wstr(u"café"), w2 = wstr(u"CAFÉ");
        t.Check(int32_t(t.Call(__imp__RtlCompareUnicodeStringN, { w1, 4, w2, 4, 1 })) == 0, "RtlCompareUnicodeStringN ignoring case (with é)");
        t.Check(t.Call(__imp__RtlUpcaseUnicodeChar, { 0xE9 }) == 0xC9 && t.Call(__imp__RtlUpcaseUnicodeChar, { 'q' }) == 'Q',
                "RtlUpcaseUnicodeChar");

        const uint32_t threadPtr = Alloc(4);
        t.Check(t.Call(__imp__ObLookupThreadByThreadId, { kernel::CurrentThread()->id, threadPtr }) == 0 &&
                mem.Read32(threadPtr) == kernel::CurrentThread()->threadObject, "ObLookupThreadByThreadId (this thread)");
        t.Check(t.Call(__imp__ObOpenObjectByPointer, { mem.Read32(threadPtr), 0, handlePtr }) == 0 && mem.Read32(handlePtr) != 0,
                "ObOpenObjectByPointer gives a handle");
        t.Call(__imp__NtClose, { mem.Read32(handlePtr) });
        t.Call(__imp__ObDereferenceObject, { mem.Read32(threadPtr) });
        t.Check(t.Call(__imp__ObLookupThreadByThreadId, { 0x7FFFFFF, threadPtr }) == 0xC000000D, "ObLookupThreadByThreadId: unknown id");

        const uint32_t basePtr = Alloc(4), sizePtr = Alloc(4), oldPtr = Alloc(4);
        mem.Write32(basePtr, 0);
        mem.Write32(sizePtr, 0x3000);
        t.Check(t.Call(__imp__NtAllocateVirtualMemory, { basePtr, sizePtr, 0x3000, 4, 0 }) == 0, "NtAllocateVirtualMemory (3 pages)");
        const uint32_t pages = mem.Read32(basePtr);
        mem.Write32(basePtr, pages + 0x1010);
        mem.Write32(sizePtr, 0x10);
        const uint32_t protect = t.Call(__imp__NtProtectVirtualMemory, { basePtr, sizePtr, 2, oldPtr, 0 });
        const uint32_t pBase = mem.Read32(basePtr), pSize = mem.Read32(sizePtr);
        t.Check(protect == 0 && pBase <= pages + 0x1010 && pBase % 0x1000 == 0 && pSize % 0x1000 == 0 &&
                pBase + pSize >= pages + 0x1020 && mem.Read32(oldPtr) == 4,
                std::format("NtProtectVirtualMemory: page-rounded, old protection PAGE_READWRITE ({:X} {:X} {:X})",
                            mem.Read32(basePtr) - pages, mem.Read32(sizePtr), mem.Read32(oldPtr)));
        mem.Write32(basePtr, pages);
        mem.Write32(sizePtr, 0);
        t.Call(__imp__NtFreeVirtualMemory, { basePtr, sizePtr, 0x8000, 0 });

        // A flash file: its volume (read-only), and a delete there is refused.
        auto attributes = [&](const char* path) {
            const uint32_t ansi = Alloc(8), oa = Alloc(12);
            t.Call(__imp__RtlInitAnsiString, { ansi, cstr(path) });
            mem.Write32(oa + 0, 0);
            mem.Write32(oa + 4, ansi);
            mem.Write32(oa + 8, 0x40);
            return oa;
        };
        const uint32_t iosb = Alloc(8), info = Alloc(0x200);
        const uint32_t openStatus = t.Call(__imp__NtOpenFile, { handlePtr, 0x80100000, attributes("\\SystemRoot\\xenonjklatin.xtt"), iosb, 1, 0x40 });
        t.Check(openStatus == 0, std::format("NtOpenFile of a flash file ({:08X})", openStatus));
        const uint32_t file = mem.Read32(handlePtr);
        const uint32_t sizeStatus = t.Call(__imp__NtQueryVolumeInformationFile, { file, iosb, info, 0x18, 3 });
        t.Check(sizeStatus == 0 &&
                mem.Read64(info) > mem.Read64(info + 8) && mem.Read64(info + 8) > 0 && mem.Read32(info + 0x10) == 32 &&
                mem.Read32(info + 0x14) == 512, std::format("volume size: {} of {} clusters free, 16 KiB clusters",
                mem.Read64(info + 8), mem.Read64(info)));
        const uint32_t volumeStatus = t.Call(__imp__NtQueryVolumeInformationFile, { file, iosb, info, 0x100, 1 });
        t.Check(volumeStatus == 0 &&
                mem.Read32(iosb + 4) == 0x11 + mem.Read32(info + 0x0C), std::format("volume information: label of {} bytes",
                mem.Read32(info + 0x0C)));
        t.Check(t.Call(__imp__NtQueryVolumeInformationFile, { file, iosb, info, 0x10F, 5 }) == 0 && mem.Read32(info + 8) == 4 &&
                std::string(reinterpret_cast<const char*>(mem.Translate(info + 0x0C)), 4) == "FATX", "file system: FATX");
        t.Check(t.Call(__imp__NtQueryVolumeInformationFile, { file, iosb, info, 0x0E, 5 }) == 0x80000005,
                "file system name in a short buffer: STATUS_BUFFER_OVERFLOW");
        t.Call(__imp__NtClose, { file });
        t.Check(t.Call(__imp__NtDeleteFile, { attributes("\\SystemRoot\\xenonjklatin.xtt") }) == 0xC0000022,
                "NtDeleteFile on the read-only flash: access denied");
        t.Check(t.Call(__imp__NtDeleteFile, { attributes("\\SystemRoot\\no_such_file.bin") }) == 0xC0000034,
                "NtDeleteFile of a missing file: not found");

        AvatarTests(t);

        // ---- XAM strings from xam.xex's tables ----
        auto wideAt = [&](uint32_t p) {
            std::string out;
            for (uint32_t i = 0; i < 64; i++)
            {
                const uint16_t c = mem.Read16(p + i * 2);
                if (c == 0)
                    break;
                out += char(c);
            }
            return out;
        };
        const uint32_t text = Alloc(128);
        t.Check(t.Call(__imp__XamGetLanguageLocaleString, { 1, 36, 32, text }) == 0 && wideAt(text) == "en-US",
                "XamGetLanguageLocaleString(English, United States) = en-US");
        t.Check(t.Call(__imp__XamGetLanguageLocaleString, { 2, 20, 32, text }) == 0 && wideAt(text) == "ja-JP",
                "XamGetLanguageLocaleString(Japanese, Japan) = ja-JP");
        t.Check(t.Call(__imp__XamGetLanguageLocaleString, { 1, 36, 4, text }) == 0x8007007A && wideAt(text) == "en-",
                "a 4-character buffer: en- and STRSAFE_E_INSUFFICIENT_BUFFER");
        t.Check(t.Call(__imp__XamGetLocaleString, { 35, 8, text }) == 0 && wideAt(text) == "GB", "XamGetLocaleString(35) = GB");
        t.Check(t.Call(__imp__XamGetOnlineCountryFromLocale, { 36 }) == 103 && t.Call(__imp__XamGetOnlineCountryFromLocale, { 35 }) == 35,
                "XamGetOnlineCountryFromLocale: US 103, GB 35 (the table xam_info.cpp already had)");
        t.Check(t.Call(__imp__XamGetOnlineLanguageAndCountryString, { 1, 103, 32, text }) == 0 && wideAt(text) == "en-US",
                "XamGetOnlineLanguageAndCountryString(1, 103) = en-US");

        RunTitleHostChecks(t);

        Log("Kernel tests: {}", t.failures ? std::format("{} FAILED", t.failures) : "all passed");
        return t.failures;
    }
}

namespace kernel
{
    int RunKernelTests(bool titleChecksOnly)
    {
        std::atomic<int> result = -1;
        StartHostThread([&result, titleChecksOnly] {
            ThreadParams params;
            params.stackSize = 0x20000;
            GuestThread* thread = CreateThread(params);
            PPCContext* ctx = AttachHostThread(thread);
            if (titleChecksOnly)
            {
                Runner t{ *ctx, guest::g_memory.base };
                RunTitleHostChecks(t);
                Log("Kernel tests: {}", t.failures ? std::format("{} FAILED", t.failures) : "all passed");
                result = t.failures;
            }
            else
                result = Run(*ctx, guest::g_memory.base);
        });
        while (result < 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return result;
    }
}
