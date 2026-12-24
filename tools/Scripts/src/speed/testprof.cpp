// testprof.cpp -- where a program's time goes, from outside: starts it, and every few milliseconds stops each of its threads that has used
// processor time since the last look and records the call stack. Prints the functions with the most samples, exclusive (the leaf) and inclusive.
// The program needs a .pdb beside it for names (public symbols are enough: link /DEBUG).
//
//     testprof.exe [-of NAME] [-lines N] [-seconds N] program.exe arguments...
//
// -of: the callers of the functions with NAME in their name. -seconds: ends the program after so long and reports what it saw.
#include <windows.h>
#include <dbghelp.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

HANDLE g_process = nullptr;

std::uint64_t cpu_of(HANDLE thread) {
    FILETIME c, e, k, u;
    if (!GetThreadTimes(thread, &c, &e, &k, &u)) return 0;
    const auto n = [](const FILETIME& f) { return (static_cast<std::uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
    return n(k) + n(u);
}

std::string name_of(DWORD64 address, std::unordered_map<DWORD64, std::string>& cache) {
    if (const auto it = cache.find(address); it != cache.end()) return it->second;
    alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO) + 512];
    auto* sym = reinterpret_cast<SYMBOL_INFO*>(buffer);
    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    sym->MaxNameLen = 511;
    DWORD64 displacement = 0;
    std::string name = "?";
    if (SymFromAddr(g_process, address, &displacement, sym)) name = sym->Name;
    return cache[address] = name;
}

struct Seen {
    HANDLE handle = nullptr;
    std::uint64_t cpu = 0;
};

}  // namespace

int main(int argc, char** argv) {
    std::string of, command;
    std::size_t lines = 45, limit = 0;
    int i = 1;
    for (; i + 1 < argc && argv[i][0] == '-'; i += 2) {
        if (std::string(argv[i]) == "-of") of = argv[i + 1];
        else if (std::string(argv[i]) == "-lines") lines = std::strtoul(argv[i + 1], nullptr, 10);
        else if (std::string(argv[i]) == "-seconds") limit = std::strtoul(argv[i + 1], nullptr, 10);
    }
    if (i >= argc) return std::puts("testprof [-of NAME] [-lines N] [-seconds N] program.exe arguments..."), 2;
    for (; i < argc; ++i) command += (command.empty() ? "\"" : " \"") + std::string(argv[i]) + "\"";
    STARTUPINFOA si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) return std::printf("cannot start %s\n", command.c_str()), 1;
    g_process = pi.hProcess;
    Sleep(500);   // (its modules are loaded)
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    SymInitialize(g_process, nullptr, TRUE);
    std::map<DWORD, Seen> threads;
    std::vector<std::vector<DWORD64>> stacks;
    ULONGLONG listed = 0;
    const ULONGLONG begun = GetTickCount64();
    while (WaitForSingleObject(pi.hProcess, 5) == WAIT_TIMEOUT) {
        if (limit != 0 && GetTickCount64() - begun > limit * 1000ull) {
            TerminateProcess(pi.hProcess, 3);
            WaitForSingleObject(pi.hProcess, 10000);
            break;
        }
        if (GetTickCount64() - listed > 250) {   // the threads there are now
            listed = GetTickCount64();
            const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
            THREADENTRY32 t{};
            t.dwSize = sizeof t;
            for (BOOL more = Thread32First(snap, &t); more; more = Thread32Next(snap, &t))
                if (t.th32OwnerProcessID == pi.dwProcessId && !threads.count(t.th32ThreadID))
                    if (const HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, t.th32ThreadID)) threads[t.th32ThreadID] = {h, 0};
            CloseHandle(snap);
        }
        for (auto& [id, th] : threads) {
            const std::uint64_t now = cpu_of(th.handle);
            if (now == th.cpu) continue;
            th.cpu = now;
            if (SuspendThread(th.handle) == static_cast<DWORD>(-1)) continue;
            CONTEXT c{};
            c.ContextFlags = CONTEXT_FULL;
            std::vector<DWORD64> stack;
            if (GetThreadContext(th.handle, &c)) {
                STACKFRAME64 f{};
                f.AddrPC = {c.Rip, 0, AddrModeFlat};
                f.AddrFrame = {c.Rbp, 0, AddrModeFlat};
                f.AddrStack = {c.Rsp, 0, AddrModeFlat};
                while (stack.size() < 64 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, g_process, th.handle, &f, &c, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) && f.AddrPC.Offset != 0)
                    stack.push_back(f.AddrPC.Offset);
            }
            ResumeThread(th.handle);
            if (!stack.empty()) stacks.push_back(std::move(stack));
        }
    }
    FILETIME c, e, k, u;
    GetProcessTimes(pi.hProcess, &c, &e, &k, &u);
    const auto seconds = [](const FILETIME& a) { return ((static_cast<std::uint64_t>(a.dwHighDateTime) << 32) | a.dwLowDateTime) / 1e7; };
    std::printf("\ntestprof: %.1f s, processor time %.1f s user, %.1f s system (its child processes not counted)\n", seconds(e) - seconds(c), seconds(u), seconds(k));
    std::unordered_map<DWORD64, std::string> names;
    std::map<std::string, std::size_t> leaf, any, chains;
    for (const auto& stack : stacks) {
        ++leaf[name_of(stack[0], names)];
        std::set<std::string> once;
        for (const DWORD64 a : stack) once.insert(name_of(a, names));
        for (const std::string& n : once) ++any[n];
        if (of.empty()) continue;
        for (std::size_t d = 0; d < stack.size(); ++d) {
            if (name_of(stack[d], names).find(of) == std::string::npos) continue;
            std::string chain;
            for (std::size_t up = d; up < stack.size() && up < d + 7; ++up) chain += (chain.empty() ? "" : " < ") + name_of(stack[up], names).substr(0, 60);
            ++chains[chain];
            break;
        }
    }
    const auto print = [&](const char* title, const std::map<std::string, std::size_t>& hits) {
        std::vector<std::pair<std::size_t, std::string>> v;
        for (const auto& [n, count] : hits) v.emplace_back(count, n);
        std::sort(v.rbegin(), v.rend());
        std::printf("\n%s (%zu samples)\n", title, stacks.size());
        for (std::size_t n = 0; n < v.size() && n < lines; ++n) std::printf("  %5.1f%%  %s\n", 100.0 * static_cast<double>(v[n].first) / static_cast<double>(stacks.size()), v[n].second.substr(0, 460).c_str());
    };
    print("exclusive", leaf);
    print("inclusive", any);
    if (!of.empty()) print("callers", chains);
    return 0;
}
