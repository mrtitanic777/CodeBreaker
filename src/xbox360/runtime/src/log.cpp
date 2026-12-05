#include "log.h"

#include "live/client.h"
#include "transition/transition.h"

#include "platform/platform.h"

#include <atomic>

namespace logging
{
    // The log's file name: the program's own, <program>.log (in the working directory, the title's folder); loaded
    // into another program (Minecraft.title.dll in Native Dashboard) the module's name up to its first dot.
    const std::string& DefaultFile()
    {
        static const std::string name = [] {
            std::string stem = platform::ProgramPath().filename().string();
            if (const size_t dot = stem.find('.'); dot != std::string::npos)
                stem = stem.substr(0, dot);
            return (stem.empty() ? std::string("x360") : stem) + ".log";
        }();
        return name;
    }

    void Write(const std::string& line)
    {
        static std::mutex mutex;
        // A dashboard started by the previous one (XamLoaderLaunchTitleEx, kernel/xam_loader.cpp) continues its log.
        // CB_LOG=<file>: another log (the launcher's thumbnail runs, beside the launcher's own).
        static FILE* file = std::fopen(std::getenv("CB_LOG") && std::getenv("CB_LOG")[0] ? std::getenv("CB_LOG") : DefaultFile().c_str(),
                                       std::getenv("XBOX360RECOMP_DASH_RELAUNCH") ? "a" : "w");
        // CB_LOG_TIME=1: each line starts with the milliseconds since the first one (finding hitches).
        static const bool timed = [] { const char* v = std::getenv("CB_LOG_TIME"); return v && v[0] == '1'; }();
        static const uint64_t start = platform::TickCount();
        std::lock_guard lock(mutex);
        std::fprintf(stderr, "%s\n", line.c_str());
        if (file)
        {
            if (timed)
                std::fprintf(file, "[%7llu] ", static_cast<unsigned long long>(platform::TickCount() - start));
            std::fprintf(file, "%s\n", line.c_str());
            std::fflush(file);
        }
        live::SendLog(line); // kept only with live_log (console_settings.ini); queued, sent by the client's thread
    }

    void Flush()
    {
        std::fflush(nullptr);
        live::FlushLog();
    }
}

namespace logging
{
    void ShowFatal(const std::string& message)
    {
        // A Windows program has no console (CMakeLists: /SUBSYSTEM:WINDOWS): the error goes in a box (not in headless
        // test runs, which must not wait), above a transition's black cover (taken away first).
        const char* headless = std::getenv("CB_HEADLESS");
        if (platform::HasConsole() || (headless && headless[0] == '1'))
            return;
        transition::Uncover();
        platform::ShowFatalError(message + "\n\nThe log is " + DefaultFile() + " in the title's folder.");
    }

    namespace
    {
        std::atomic<EndHandler> g_endHandler{ nullptr };
    }

    void SetEndHandler(EndHandler handler) { g_endHandler = handler; }

    bool InHostProcess() { return g_endHandler.load() != nullptr; }

    [[noreturn]] void EndProcess(unsigned code)
    {
        if (const EndHandler handler = g_endHandler.load())
        {
            handler(code);   // the host program ends this process (or starts its dashboard again and ends it)
            for (;;)
                platform::SleepMs(platform::kForever);
        }
        if (code == kEndConsoleOff)
            code = 0;
        platform::EndProcess(int(code));
    }

    void PauseIfOwnConsole()
    {
        if (InHostProcess())
            return;   // in Native Dashboard's process: no console of ours
        platform::PauseIfOwnConsole();
    }
}
