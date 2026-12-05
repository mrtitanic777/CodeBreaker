#include "log.h"

#include "live/client.h"
#include "transition/transition.h"

#include <windows.h>

#include <atomic>
#include <conio.h>

namespace logging
{
    // The log's file name: the program's own, <program>.log (in the working directory, the title's folder); loaded
    // into another program (Minecraft.title.dll in Native Dashboard) the module's name up to its first dot.
    const std::string& DefaultFile()
    {
        static const std::string name = [] {
            char path[MAX_PATH] = {};
            HMODULE self = nullptr;
            GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCSTR>(&DefaultFile), &self);
            GetModuleFileNameA(self, path, MAX_PATH);
            std::string stem = path;
            if (const size_t slash = stem.find_last_of("\\/"); slash != std::string::npos)
                stem = stem.substr(slash + 1);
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
        static const ULONGLONG start = GetTickCount64();
        std::lock_guard lock(mutex);
        std::fprintf(stderr, "%s\n", line.c_str());
        if (file)
        {
            if (timed)
                std::fprintf(file, "[%7llu] ", GetTickCount64() - start);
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
        if (GetConsoleWindow() || (headless && headless[0] == '1'))
            return;
        transition::Uncover();
        const std::string text = message + "\n\nThe log is " + DefaultFile() + " in the title's folder.";
        std::wstring wide(size_t(MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0)), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), wide.data(), int(wide.size()));
        MessageBoxW(nullptr, wide.c_str(), L"Xbox 360", MB_OK | MB_ICONERROR | MB_TOPMOST);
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
                Sleep(INFINITE);
        }
        if (code == kEndConsoleOff)
            code = 0;
        TerminateProcess(GetCurrentProcess(), code);
        std::_Exit(int(code));
    }

    void PauseIfOwnConsole()
    {
        if (InHostProcess())
            return;   // in Native Dashboard's process: no console of ours
        DWORD processes[2];
        if (GetConsoleProcessList(processes, 2) == 1)
        {
            std::fprintf(stderr, "\nPress any key to close this window.\n");
            _getch();
        }
    }
}
