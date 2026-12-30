// The title host: runs one statically recompiled Xbox 360 title (its default.xex, recompiled by
// XenonRecomp into the library linked into this program) on CodeBreaker's Xbox 360 runtime.
//
// Usage: <title>.exe [title folder]
// The title folder holds the title's files as the disc or package has them, without its XEX files (the
// program carries its modules' images); it is the title's game: device. Without
// an argument it is assets\ beside the program or in the nearest parent of the
// executable that has it. console_settings.ini and content/ (the hard drive: saves, profiles) are
// kept there too. A nand/ folder, the console's flash files from the user's own NAND dump, is
// mounted as \Device\Flash when present (the system UI's fonts and skin come from it).
#include "gpu/gpu.h"
#include "gpu/presenter.h"
#include "gpu/renderer.h"
#include "gpu/shader_cache.h"
#include "gpu/shader_tests.h"
#include "input.h"
#include "kernel/kernel.h"
#include "kernel/users.h"
#include "guide/guide.h"
#include "kernel/storage.h"
#include "modules.h"
#include "platform/platform.h"
#include "settings.h"
#include "vfs.h"

#include <filesystem>
#include <format>
#include <thread>

// The recompiled title linked into this program (its library's module_info.cpp).

namespace
{
    // Reports a fault inside the guest address space with the guest address and the guest call site.
    platform::FaultAction GuestFaultHandler(platform::Fault& fault)
    {
        const auto* thread = kernel::CurrentThread();
        const bool violation = fault.kind == platform::FaultKind::kAccessViolation;
        const bool fatalCode = violation || fault.kind == platform::FaultKind::kStackOverflow ||
            fault.kind == platform::FaultKind::kIllegalInstruction;
        const void* target = fault.address;
        // Inside Native Dashboard's process (logging::InHostProcess): the dashboard's own threads and its exceptions
        // are its business; only the title's threads and faults in guest memory are ours.
        if (kernel::ProfilerWalking()) // CB_PROFILE_HOST: a stack it cannot follow is its own to give up on
            return platform::FaultAction::kPass;
        if (logging::InHostProcess() && !thread && !(violation && guest::g_memory.IsGuestPointer(target)))
            return platform::FaultAction::kPass;
        uint32_t tableSlot = 0;
        if (violation && guest::g_memory.FunctionTableAddress(target, tableSlot))
            Fatal("Indirect call to {:08X}, outside every recompiled module, on thread {} (lr={:08X}, r1={:08X})",
                tableSlot, thread ? thread->id : 0,
                thread && thread->context ? uint32_t(thread->context->lr) : 0,
                thread && thread->context ? thread->context->r1.u32 : 0);
        if (fatalCode && !(violation && guest::g_memory.IsGuestPointer(target)))
            Fatal("Host exception {:08X} at rip {:p} (program +{:X}; target {:p}) on guest thread {} (lr={:08X}, "
                "r1={:08X}; host stack{})", fault.code, fault.pc,
                reinterpret_cast<uintptr_t>(fault.pc) - platform::ProgramBase(),
                target, thread ? thread->id : 0,
                thread && thread->context ? uint32_t(thread->context->lr) : 0,
                thread && thread->context ? thread->context->r1.u32 : 0, platform::HostStack(fault));
        if (!violation || target == nullptr)
            return platform::FaultAction::kPass;
        kernel::WriteFaultDump(thread ? thread->context : nullptr);
        // The recompiled function the fault is in: the one whose host code starts nearest below rip.
        uint32_t function = 0;
        uintptr_t best = 0;
        const auto rip = reinterpret_cast<uintptr_t>(fault.pc);
        for (const modules::LoadedModule* m : modules::All())
            if (m->recompiled)
                for (const PPCFuncMapping* f = m->recompiled->mappings; f->host; f++)
                    if (const auto host = reinterpret_cast<uintptr_t>(f->host); host <= rip && host > best)
                    {
                        best = host;
                        function = uint32_t(f->guest);
                    }
        Fatal("Guest memory {} fault at {:08X} in guest function {:08X} (host +{:X}) on thread {} (last guest call "
            "site lr={:08X}, r1={:08X}; stack {}; host stack{})",
            fault.write ? "write" : fault.execute ? "execute" : "read", guest::g_memory.ToGuest(target), function, rip - best,
            thread ? thread->id : 0,
            thread && thread->context ? uint32_t(thread->context->lr) : 0,
            thread && thread->context ? thread->context->r1.u32 : 0,
            thread && thread->context ? kernel::GuestBacktrace(*thread->context) : std::string(),
            platform::HostStack(fault));
    }

    std::filesystem::path ProgramDirectory()
    {
        return platform::ProgramPath().parent_path();
    }

    // The title's files: the first argument, else assets\ beside the program or in a parent folder (recompile-project's layout).
    std::filesystem::path FindTitleFolder(int argc, char** argv)
    {
        namespace fs = std::filesystem;
        // A launcher may pass options of its own, so only a folder is taken.
        std::error_code ec;
        if (argc > 1 && fs::is_directory(argv[1], ec))
            return fs::absolute(argv[1]);
        fs::path dir = ProgramDirectory();
        for (int i = 0; i < 5 && !dir.empty(); i++, dir = dir.parent_path())
        {
            if (fs::is_directory(dir / "assets"))
                return dir / "assets";
            if (dir == dir.parent_path())
                break;
        }
        Fatal("No assets folder beside the program (or in its parent folders). Pass the title folder as the first argument.");
    }
}

// The title's module: its image compiled into the program, else (a project from before images were compiled in) its
// module image file (codebreaker x360-image default.xex default.x3m) in the title folder or the project's src\.
const modules::LoadedModule& LoadTitleModule(const std::filesystem::path& folder)
{
    if (modules::Title().image)
        return modules::Load(modules::Title());
    const std::filesystem::path image = std::filesystem::path(modules::Title().name).replace_extension(".x3m");
    for (const std::filesystem::path& p : { folder / image, folder.parent_path() / "src" / image })
        if (std::filesystem::exists(p))
        {
            Log("{}: no image compiled in, loaded from {}", modules::Title().name, p.string());
            return modules::Load(p.string(), modules::Title());
        }
    Fatal("{}: no image compiled in, and no {} in {} (or ..\\src; codebreaker x360-image makes it)", modules::Title().name,
        image.string(), folder.string());
}

// Runs the title in `folder` until it ends (title_module.cpp: Native Dashboard runs it in its own process).
int RunTitleHost(const std::filesystem::path& folder)
{
    // The emulated console is the foreground workload: above normal so a busy machine (compiles, other games) does
    // not starve the guest threads, the command processor and the audio feeders (late frames, 100+ ms frames).
    // CB_NORMAL_PRIORITY=1 keeps the default.
    if (const char* v = std::getenv("CB_NORMAL_PRIORITY"); !(v && v[0] == '1'))
        platform::RaiseProcessPriority();
    std::filesystem::current_path(folder);
    platform::AddFaultHandler(GuestFaultHandler, true);
    LoadSettings(folder.string());
    // CB_CORES=1 spreads the busy threads over the processor's cores (platform.h).
    if (const char* v = std::getenv("CB_CORES"); v && v[0] == '1' && !logging::InHostProcess())
        Log("Processor: {}", platform::SpreadOverCores() ? "one thread to a core" : "the threads are left to Windows");

    // The title's own files are its game: device (and the disc drive it was read from).
    vfs::MountDevice("game", folder, true);
    vfs::MountDevice("d", folder, true);
    vfs::MountDevice("\\Device\\Cdrom0", folder, true);
    // The console's flash file system, when the user has extracted it from their NAND dump.
    if (const std::filesystem::path flash = folder / "nand"; std::filesystem::exists(flash))
    {
        vfs::MountDevice("\\Device\\Flash", flash, true);
        vfs::CreateLink("\\SystemRoot", "\\Device\\Flash");
    }

    guest::g_memory.Reserve();
    modules::Initialize();
    input::Initialize();
    gpu::Initialize();
    gpu::StartPresenter(Settings().videoWidth, Settings().videoHeight);
    kernel::storage::Initialize();
    kernel::Initialize(0, 0, 0, 0, 0);
    kernel::InitializeAudio();
    kernel::InitializeGuide();

    const modules::LoadedModule& loaded = LoadTitleModule(folder);
    const xex::Module& title = loaded.xex;
    kernel::SetTitleModules(modules::Title().extras);   // the title's other modules, loaded by XexLoadImage by name
    kernel::SetExecutable(loaded.handle, loaded.xexHeader, title.titleId, title.tls.slotCount, title.tls.dataSize,
        title.tls.rawDataAddress, title.tls.rawDataSize);
    Log("Title {:08X}: entry {:08X}, stack {:X}, TLS {} slots, {:X} bytes of data ({:X} initialised at {:08X})",
        title.titleId, title.entryPoint, title.defaultStackSize, title.tls.slotCount, title.tls.dataSize,
        title.tls.rawDataSize, title.tls.rawDataAddress);
    // Our Xbox LIVE (console_settings.ini live_server): profiles that sign in go online on its server
    // (kernel/xam_live.cpp), as the title's own client (its title ID, known now).
    kernel::InitializeLive();
    // Started by Native Dashboard: its sign-ins go on (kernel/users.h HostedSignIns). Run on its own, the first profile is
    // signed in to controller 1, as a console set to sign it in does: without one a title has no saves. A dashboard that
    // started it as a program of its own (kernel/game_import.cpp) says who is signed in there.
    if (kernel::users::HostedSignIns() || !std::getenv("XBOX360RECOMP_LIVE"))
        kernel::users::Initialize();
    // The Guide's Recent and Beacons & Activity: the title running (the profile's played titles from its GPD).
    {
        guide::RecentSources recent;
        recent.runningTitleId = title.titleId;
        guide::SetRecentSources(std::move(recent));
    }

    // Stall watchdog: when no frame is presented for CB_WATCHDOG seconds (default 30, 0 = off), log what every
    // guest thread is doing (once per stall).
    const int watchdogSeconds = [] { const char* v = std::getenv("CB_WATCHDOG"); return v ? std::atoi(v) : 30; }();
    if (watchdogSeconds > 0)
        std::thread([watchdogSeconds] {
            uint64_t lastFrame = gpu::SwapCount();
            int idle = 0;
            for (;;)
            {
                platform::SleepMs(1000);
                const uint64_t frame = gpu::SwapCount();
                idle = frame == lastFrame ? idle + 1 : 0;
                lastFrame = frame;
                if (idle == watchdogSeconds)
                {
                    kernel::DumpThreads(std::format("no frame presented for {} s after frame {}", idle, frame));
                    Log("  GPU ring: read pointer {:X}, write pointer {:X}; {}", gpu::ReadRegister(gpu::reg::kCpRbRptr),
                        gpu::ReadRegister(gpu::reg::kCpRbWptr), gpu::DescribeCommandProcessor());
                }
            }
        }).detach();

    gpu::PrepareRenderer();
    // CB_REPLAY_TRACE=<file.xtr> [CB_REPLAY_FRAMES=<n>]: instead of running the title, its GPU commands as a
    // Xenia-based renderer recorded them are drawn by this renderer (frames saved with CB_PRESENT_DUMP), to compare the
    // two on the same input.
    if (const char* trace = std::getenv("CB_REPLAY_TRACE"); trace && *trace)
    {
        const char* frames = std::getenv("CB_REPLAY_FRAMES");
        gpu::ReplayTrace(trace, frames ? std::strtoull(frames, nullptr, 10) : 0);
        platform::EndProcess(0);
    }
    // The pixel shaders the title carries, compiled before they are drawn with (gpu/shader_cache.h). CB_BUILD_SHADERS=1, or a file or
    // folder: that, for all of its files, instead of running the title; the exit code is the number that failed.
    {
        const uint8_t* image = guest::g_memory.Translate(title.imageBase);
        const char* build = std::getenv("CB_BUILD_SHADERS");
        if (build && *build && std::string(build) != "0")
        {
            const int failures = gpu::BuildShaders(image, title.imageSize, std::string(build) == "1" ? folder : std::filesystem::path(build));
            logging::PauseIfOwnConsole();
            platform::EndProcess(failures);
        }
        if (!std::getenv("CB_SHADER_TEST") && !std::getenv("CB_KERNEL_TEST") && !std::getenv("CB_REPLAY_TRACE"))
            gpu::CompileShadersAhead(image, title.imageSize);
    }
    // CB_SHADER_TEST=1: the GPU's verification instead of the title (gpu/shader_tests.cpp: the shader translator, the
    // output merger and resolves; gpu/renderer.cpp SelfTest: the display gamma and present pass, then the texture untile
    // pass, volumes included, and sampling); 2 runs the renderer's part only. The exit code is the number of failures.
    if (const char* test = std::getenv("CB_SHADER_TEST"); test && (test[0] == '1' || test[0] == '2'))
    {
        int failures = test[0] == '1' ? gpu::RunShaderTests() : 0;
        failures += gpu::RunRendererTests();
        Log("GPU tests: {} failures", failures);
        logging::PauseIfOwnConsole();
        platform::EndProcess(failures);
    }
    // CB_KERNEL_TEST=2 (kernel/kernel_tests.cpp): the kernel checks a title's program can run (1 is the dashboard's
    // whole set) run instead of the title; the exit code is the number of failed checks (the results are in CB_LOG).
    if (const char* test = std::getenv("CB_KERNEL_TEST"); test && (test[0] == '1' || test[0] == '2'))
    {
        const int failures = kernel::RunKernelTests(test[0] == '2');
        logging::PauseIfOwnConsole();
        platform::EndProcess(failures);
    }
    kernel::ThreadParams params;
    params.stackSize = title.defaultStackSize;
    params.startAddress = title.entryPoint;
    params.mainThread = true;
    params.processType = kernel::kProcessTypeTitle;
    kernel::GuestThread* mainThread = kernel::CreateThread(params);
    kernel::StartThread(mainThread);
    platform::Join(mainThread->hostHandle);
    Log("{} main thread exited with {:08X}", modules::Title().name, mainThread->exitCode);
    logging::PauseIfOwnConsole();
    // The runtime's host threads (command processor, vblank, audio, presenter) never stop; returning from main would
    // run static destructors underneath them. End the process at once instead (in Native Dashboard: its dashboard
    // again, as the console loads it after a title).
    kernel::users::SaveSignIns();
    logging::Flush();
    logging::EndProcess(logging::kEndToDashboard);
}

// The title's code as a library of a native program (library_module.cpp X360LibraryStart): the console's memory, kernel,
// XAM, Xbox LIVE and audio, and the title's image loaded, but no title thread, no GPU, no window of its own and no input.
// The program then calls the guest functions it wants (TU0's Windows build: the console's QNet). The current folder is
// the program's, not changed here.
const modules::LoadedModule& StartTitleLibrary(const std::filesystem::path& folder)
{
    platform::AddFaultHandler(GuestFaultHandler, true);
    LoadSettings(folder.string());
    vfs::MountDevice("game", folder, true);
    vfs::MountDevice("d", folder, true);
    guest::g_memory.Reserve();
    modules::Initialize();
    kernel::storage::Initialize();
    kernel::Initialize(0, 0, 0, 0, 0);
    kernel::InitializeAudio();
    const modules::LoadedModule& loaded = LoadTitleModule(folder);
    const xex::Module& title = loaded.xex;
    kernel::SetTitleModules(modules::Title().extras);
    kernel::SetExecutable(loaded.handle, loaded.xexHeader, title.titleId, title.tls.slotCount, title.tls.dataSize,
        title.tls.rawDataAddress, title.tls.rawDataSize);
    Log("Title {:08X} as a library: entry {:08X}, TLS {} slots", title.titleId, title.entryPoint, title.tls.slotCount);
    kernel::InitializeLive();
    if (kernel::users::HostedSignIns())
        kernel::users::Initialize();
    return loaded;
}

// A title's main (title_start.cpp).
extern "C" X360_API int X360Main(int argc, char** argv)
{
    return RunTitleHost(FindTitleFolder(argc, argv));
}
