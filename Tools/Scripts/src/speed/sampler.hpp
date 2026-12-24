// sampler.hpp -- where a thread's time goes, for x86prof and decprof: a second thread suspends it every ~100 us and records its call stack
// (no administrator rights, no kernel tracing). report() prints the functions with the most samples: exclusive (the leaf) and inclusive.
#pragma once
#include <windows.h>
#include <dbghelp.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

// ---- the sampler ----------------------------------------------------------------------------------------------------------------
struct Sampler {
    // (nothing is allocated while the worker is suspended: it may hold the heap's lock)
    static constexpr std::size_t kDepth = 48, kMax = 400000;
    HANDLE target = nullptr;
    std::atomic<bool> stop{false};
    std::vector<DWORD64> frames = std::vector<DWORD64>(kDepth * kMax);
    std::vector<std::uint8_t> depths = std::vector<std::uint8_t>(kMax);
    std::size_t taken = 0;
    std::thread thread;

    void start(HANDLE t) {
        target = t;
        thread = std::thread([this] {
            while (!stop.load() && taken < kMax) {
                if (SuspendThread(target) != static_cast<DWORD>(-1)) {
                    CONTEXT ctx{};
                    ctx.ContextFlags = CONTEXT_FULL;
                    if (GetThreadContext(target, &ctx)) {
                        DWORD64* st = &frames[taken * kDepth];
                        std::size_t depth = 0;
                        for (; depth < kDepth && ctx.Rip != 0; ++depth) {
                            st[depth] = ctx.Rip;
                            DWORD64 image = 0;
                            PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(ctx.Rip, &image, nullptr);
                            if (fn == nullptr) {   // a leaf: the return address is at RSP
                                ctx.Rip = *reinterpret_cast<DWORD64*>(ctx.Rsp);
                                ctx.Rsp += 8;
                            } else {
                                void* handler_data = nullptr;
                                DWORD64 frame = 0;
                                RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, ctx.Rip, fn, &ctx, &handler_data, &frame, nullptr);
                            }
                        }
                        depths[taken++] = static_cast<std::uint8_t>(depth);
                    }
                    ResumeThread(target);
                }
                const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(100);
                while (std::chrono::steady_clock::now() < until) std::this_thread::yield();
            }
        });
    }
    void finish() {
        stop = true;
        thread.join();
    }
};

inline std::string name_of(DWORD64 address, std::unordered_map<DWORD64, std::string>& cache) {
    auto it = cache.find(address);
    if (it != cache.end()) return it->second;
    alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO) + 512];
    auto* sym = reinterpret_cast<SYMBOL_INFO*>(buffer);
    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    sym->MaxNameLen = 511;
    DWORD64 displacement = 0;
    std::string name;
    if (SymFromAddr(GetCurrentProcess(), address, &displacement, sym)) {
        name = sym->Name;
    } else {
        HMODULE m = nullptr;
        char mod[MAX_PATH] = "?";
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(address), &m))
            GetModuleFileNameA(m, mod, MAX_PATH);
        const char* base = std::strrchr(mod, '\\');
        name = std::string("[") + (base ? base + 1 : mod) + "]";
    }
    return cache[address] = name;
}

inline void symbols() {
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
    SymInitialize(GetCurrentProcess(), nullptr, TRUE);
}

inline HANDLE this_thread() {
    HANDLE self = nullptr;
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &self, 0, FALSE, DUPLICATE_SAME_ACCESS);
    return self;
}

inline void report(const Sampler& s, std::FILE* out, std::size_t lines) {
    std::unordered_map<DWORD64, std::string> names;
    std::map<std::string, std::size_t> self_hits, incl_hits;
    for (std::size_t k = 0; k < s.taken; ++k) {
        const DWORD64* st = &s.frames[k * Sampler::kDepth];
        if (s.depths[k] == 0) continue;
        ++self_hits[name_of(st[0], names)];
        std::set<std::string> seen;
        for (std::size_t d = 0; d < s.depths[k]; ++d) seen.insert(name_of(st[d], names));
        for (const std::string& n : seen) ++incl_hits[n];
    }
    auto print = [&](const char* title, const std::map<std::string, std::size_t>& hits) {
        std::vector<std::pair<std::size_t, std::string>> v;
        for (const auto& [n, c] : hits) v.emplace_back(c, n);
        std::sort(v.rbegin(), v.rend());
        std::fprintf(out, "\n%s (%zu samples)\n", title, s.taken);
        for (std::size_t i = 0; i < v.size() && i < lines; ++i)
            std::fprintf(out, "  %5.1f%%  %s\n", 100.0 * v[i].first / s.taken, v[i].second.substr(0, 150).c_str());
    };
    print("exclusive", self_hits);
    print("inclusive", incl_hits);
}

// Who the time of the functions with `name` in their name is spent for: the chain of callers of each sample, `depth` of them.
inline void callers(const Sampler& s, std::FILE* out, const std::string& name, std::size_t depth, std::size_t lines) {
    std::unordered_map<DWORD64, std::string> names;
    std::map<std::string, std::size_t> chains;
    std::size_t all = 0;
    for (std::size_t k = 0; k < s.taken; ++k) {
        const DWORD64* st = &s.frames[k * Sampler::kDepth];
        for (std::size_t d = s.depths[k]; d-- > 0;) {
            if (name_of(st[d], names).find(name) == std::string::npos) continue;
            std::string chain;
            for (std::size_t up = d; up < s.depths[k] && up <= d + depth; ++up) chain += (chain.empty() ? "" : " < ") + name_of(st[up], names).substr(0, 60);
            ++chains[chain];
            ++all;
            break;
        }
    }
    std::vector<std::pair<std::size_t, std::string>> v;
    for (const auto& [n, c] : chains) v.emplace_back(c, n);
    std::sort(v.rbegin(), v.rend());
    std::fprintf(out, "\n%s: %.1f%%\n", name.c_str(), 100.0 * all / s.taken);
    for (std::size_t i = 0; i < v.size() && i < lines; ++i) std::fprintf(out, "  %5.1f%%  %s\n", 100.0 * v[i].first / s.taken, v[i].second.c_str());
}

// The source lines most samples of the functions with `name` in their name are at (the leaf only).
inline void lines_of(const Sampler& s, std::FILE* out, const std::string& name, std::size_t lines) {
    std::unordered_map<DWORD64, std::string> names;
    std::map<std::string, std::size_t> at;
    for (std::size_t k = 0; k < s.taken; ++k) {
        const DWORD64 address = s.frames[k * Sampler::kDepth];
        if (s.depths[k] == 0 || name_of(address, names).find(name) == std::string::npos) continue;
        IMAGEHLP_LINE64 line{sizeof(IMAGEHLP_LINE64)};
        DWORD off = 0;
        std::string where = "?";
        if (SymGetLineFromAddr64(GetCurrentProcess(), address, &off, &line)) {
            where = line.FileName;
            where = where.substr(where.find_last_of("\\/") + 1) + ":" + std::to_string(line.LineNumber);
        }
        ++at[where];
    }
    std::vector<std::pair<std::size_t, std::string>> v;
    for (const auto& [n, c] : at) v.emplace_back(c, n);
    std::sort(v.rbegin(), v.rend());
    std::fprintf(out, "\n%s, by line\n", name.c_str());
    for (std::size_t i = 0; i < v.size() && i < lines; ++i) std::fprintf(out, "  %5.1f%%  %s\n", 100.0 * v[i].first / s.taken, v[i].second.c_str());
}
