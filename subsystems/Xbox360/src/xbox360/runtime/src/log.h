#pragma once

#include "ppc_lookup.h"   // X360_API

#include <cstdio>
#include <cstdlib>
#include <format>
#include <mutex>
#include <string>

// Runtime log: every line goes to stderr, to <program>.log in the working directory and, with live_log, to the
// Xbox LIVE server (live::SendLog).
namespace logging
{
    X360_API void Write(const std::string& line);
    // Before the process ends: the log file, and the lines still queued for the Xbox LIVE server (live_log).
    X360_API void Flush();
    // When the process owns its console (started by double-click), wait for a key so the last message stays visible.
    X360_API void PauseIfOwnConsole();
    // Without a console (the Windows program): the fatal error in a message box (not in CB_HEADLESS runs).
    X360_API void ShowFatal(const std::string& message);

    // The end of the title's process. On its own (the title's program) that is the process ending. Loaded into Native
    // Dashboard's process (title_module.cpp X360RunTitle: one console, the title runs under the dashboard's system)
    // the dashboard's handler decides: kEndToDashboard, the title ended or went to the dashboard (the console loads
    // the dashboard again: Native starts again at its home, the sign-ins kept), kEndConsoleOff (Turn Off Console, the
    // window closed, a test script's EXIT: everything ends), any other value a failure (Fatal: 1).
    inline constexpr unsigned kEndToDashboard = 0, kEndConsoleOff = 0xC0FF;
    [[noreturn]] X360_API void EndProcess(unsigned code);
    using EndHandler = void (*)(unsigned code);
    void SetEndHandler(EndHandler handler);
    // Running inside another program's process (a handler was set).
    bool InHostProcess();
}

template<class... Args>
void Log(std::format_string<Args...> fmt, Args&&... args)
{
    logging::Write(std::format(fmt, std::forward<Args>(args)...));
}

template<class... Args>
[[noreturn]] void Fatal(std::format_string<Args...> fmt, Args&&... args)
{
    const std::string message = std::format(fmt, std::forward<Args>(args)...);
    logging::Write("FATAL: " + message);
    logging::Flush();
    logging::ShowFatal(message);
    logging::PauseIfOwnConsole();
    logging::EndProcess(1);
}
