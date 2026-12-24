// decprof -- where decompiler.exe's time goes (docs/development/speed.md). Built by decprof.cmd.
//   decprof <description> [--at <hexVA>...]      as decompiler.exe, whose code this is: the C goes to standard output, the profile to
//                                                standard error. One thread (CB_THREADS is not used); CB_LANGUAGES as for decompiler.exe.
//   DECPROF_LINES=<n>: that many functions in each list (70); DECPROF_OF=<text;text>: who calls the functions with that in their name;
//   DECPROF_AT=<text;text>: their source lines with the most samples
#define main decompiler_main
#include "decompile/engine/decompiler.cc"
#undef main

#include "sampler.hpp"   // (after it: <windows.h> has macros named as the core's types are)
#undef LoadImage

int main(int argc, char** argv) {
    _putenv_s("CB_THREADS", "1");
    symbols();
    const char* lines = std::getenv("DECPROF_LINES");
    Sampler sampler;
    sampler.start(this_thread());
    const auto from = std::chrono::steady_clock::now();
    const int result = decompiler_main(argc, argv);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
    sampler.finish();
    std::fflush(stdout);
    std::fprintf(stderr, "%.2f s, sampled\n", seconds);
    report(sampler, stderr, lines != nullptr ? std::strtoul(lines, nullptr, 10) : 70);
    const auto each = [](const char* variable, auto&& what) {
        const char* given = std::getenv(variable);
        const std::string all = given != nullptr ? given : "";
        for (std::size_t at = 0; at < all.size();) {
            const std::size_t end = std::min(all.find(';', at), all.size());
            what(all.substr(at, end - at));
            at = end + 1;
        }
    };
    each("DECPROF_OF", [&](const std::string& name) { callers(sampler, stderr, name, 5, 14); });
    each("DECPROF_AT", [&](const std::string& name) { lines_of(sampler, stderr, name, 14); });
    return result;
}
