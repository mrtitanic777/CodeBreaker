#pragma once
// A stand-in for a runtime's "log.h" so that live/*.cpp builds into the test program: lines go to stderr.
#include <cstdio>
#include <cstdlib>
#include <format>
#include <string>

template<class... Args>
void Log(std::format_string<Args...> fmt, Args&&... args)
{
    std::fprintf(stderr, "[live] %s\n", std::format(fmt, std::forward<Args>(args)...).c_str());
}

template<class... Args>
[[noreturn]] void Fatal(std::format_string<Args...> fmt, Args&&... args)
{
    std::fprintf(stderr, "[live] FATAL: %s\n", std::format(fmt, std::forward<Args>(args)...).c_str());
    std::_Exit(1);
}
