// x86prof -- how fast the SLEIGH reader reads x86, and where its time goes (docs/development/speed.md). Built by x86prof.cmd.
//   x86prof <bits> <mode> <file>...      bits 32|64 (PE files) or 16 (any file); mode at | text | length | detail | open (the description read) | load (and one
//                                        instruction: what a program start pays) | tables (and the reader's tables made) | dump (X86PROF_DUMP=<file>: every
//                                        instruction as read, to compare two builds) | check (every instruction, and 3 million
//                                        random ones, read from the tables and by the runtime alike); X86PROF_NOSAMPLE=1: time only
// Reads the code sections of the files (up to 2 MB), walks them instruction by instruction with Reader::at() (or the part the mode
// names), and while it runs a sampling thread suspends the worker every ~100 us and records its call stack (no administrator rights,
// no kernel tracing). Prints instructions per second, then the functions with the most samples: exclusive (the leaf) and inclusive.
#ifndef X86PROF_BASE
#include "decompile/engine/sleigh_detail.hh"
#endif
#include "decompile/engine/sleigh_reader.hh"

#include <windows.h>
#include <dbghelp.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace sl = cb::decompile::sleigh;

struct Chunk {
    std::vector<std::uint8_t> bytes;
    std::uint64_t base = 0;
};

std::vector<Chunk> code_of(const char* path, int bits, std::size_t& total, std::size_t limit) {
    std::ifstream in(path, std::ios::binary);
    std::vector<std::uint8_t> f((std::istreambuf_iterator<char>(in)), {});
    std::vector<Chunk> out;
    if (bits == 16) {   // (any file's bytes, 64 KB at a time from address 0: near jumps then wrap at both ends)
        for (std::size_t from = 0; from < f.size() && total < limit; from += 0x10000) {
            Chunk c;
            c.bytes.assign(f.begin() + from, f.begin() + std::min<std::size_t>(from + 0x10000, f.size()));
            total += c.bytes.size();
            out.push_back(std::move(c));
        }
        return out;
    }
    if (f.size() < 0x40 || f[0] != 'M' || f[1] != 'Z') return out;
    const std::uint32_t pe = *reinterpret_cast<const std::uint32_t*>(&f[0x3C]);
    if (pe + 0x18 > f.size() || std::memcmp(&f[pe], "PE\0\0", 4) != 0) return out;
    const std::uint16_t machine = *reinterpret_cast<const std::uint16_t*>(&f[pe + 4]);
    if ((bits == 64) != (machine == 0x8664) || (bits == 32 && machine != 0x14C)) return out;
    const std::uint16_t nsec = *reinterpret_cast<const std::uint16_t*>(&f[pe + 6]);
    const std::uint16_t optsize = *reinterpret_cast<const std::uint16_t*>(&f[pe + 20]);
    const std::size_t opt = pe + 24;
    const std::uint64_t image_base = bits == 64 ? *reinterpret_cast<const std::uint64_t*>(&f[opt + 24]) : *reinterpret_cast<const std::uint32_t*>(&f[opt + 28]);
    for (std::size_t i = 0; i < nsec && total < limit; ++i) {
        const std::size_t s = opt + optsize + i * 40;
        const std::uint32_t va = *reinterpret_cast<const std::uint32_t*>(&f[s + 12]);
        const std::uint32_t rawsize = *reinterpret_cast<const std::uint32_t*>(&f[s + 16]);
        const std::uint32_t rawptr = *reinterpret_cast<const std::uint32_t*>(&f[s + 20]);
        const std::uint32_t flags = *reinterpret_cast<const std::uint32_t*>(&f[s + 36]);
        if (!(flags & 0x20) || rawptr + rawsize > f.size()) continue;
        const std::size_t take = std::min<std::size_t>(rawsize, limit - total);
        Chunk c;
        c.bytes.assign(f.begin() + rawptr, f.begin() + rawptr + take);
        c.base = image_base + va;
        total += take;
        out.push_back(std::move(c));
    }
    return out;
}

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

std::string name_of(DWORD64 address, std::unordered_map<DWORD64, std::string>& cache) {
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

int main(int argc, char** argv) {
    if (argc < 4) {
        std::fprintf(stderr, "x86prof <16|32|64> <at|text|length|detail|open|load|tables|dump|check|dcheck> <file>...\n");
        return 2;
    }
    // (a busy machine's other work must not decide the numbers: this process and its thread before others)
    SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    const int bits = std::atoi(argv[1]);
    const std::string mode = argv[2];
    std::vector<Chunk> chunks;
    std::size_t total = 0;
    for (int i = 3; i < argc && total < (2u << 20); ++i)
        for (Chunk& c : code_of(argv[i], bits, total, 2u << 20)) chunks.push_back(std::move(c));
    const char* sla_dir = std::getenv("CB_SLA_DIR");
    const std::string languages = sla_dir ? std::string(sla_dir) + "/" : std::string(X86PROF_LANGUAGES);   // (x86prof.cmd: the checkout's)
    const auto made = [&] {
        if (bits == 16) return sl::Reader(languages + "x86.sla", {{"addrsize", 0}, {"opsize", 0}});
        return bits == 64 ? sl::Reader(languages + "x86-64.sla", {{"longMode", 1}, {"bit64", 1}, {"addrsize", 2}, {"opsize", 1}})
                          : sl::Reader(languages + "x86.sla", {{"addrsize", 1}, {"opsize", 1}});
    };
    const sl::Reader reader = made();
#ifdef X86PROF_BASE   // (HEAD's reader: at() reads all of an instruction)
    if (mode != "at" && mode != "dump") { std::fprintf(stderr, "the base reads mode at only\n"); return 2; }
#define AT(code, size, base, address, into) into = reader.at(code, size, base, address)
#else
    const sl::Reader::Part part = mode == "length" ? sl::Reader::Part::Length : mode == "text" ? sl::Reader::Part::Text : sl::Reader::Part::All;
#define AT(code, size, base, address, into) reader.at(code, size, base, address, into, part)
#endif

#ifndef X86PROF_BASE
    if (mode != "open" && mode != "load" && mode != "tables") reader.use_tables(true);   // (from the first instruction: what is measured is the reading)
#endif
    const bool warm_passes = std::getenv("X86PROF_WARM") != nullptr;
    auto walk = [&](std::size_t& count) {
        if (mode == "open") {
            for (int k = 0; k < 5; ++k, ++count) (void)made();
            return;
        }
#ifndef X86PROF_BASE
        if (mode == "tables") {
            static const std::uint8_t kReturn[] = {0xC3, 0x90};
            for (int k = 0; k < 5; ++k, ++count) {
                const sl::Reader r = made();
                r.use_tables(true);
                (void)r.at(kReturn, sizeof kReturn, 0x1000, 0x1000);
            }
            return;
        }
#endif
        if (mode == "load") {
            static const std::uint8_t kReturn[] = {0xC3, 0x90};
            for (int k = 0; k < 5; ++k, ++count) (void)made().at(kReturn, sizeof kReturn, 0x1000, 0x1000);
            return;
        }
#ifndef X86PROF_BASE
        // (each pass reads cold: what the reader keeps of a pass before would make it a measure of remembering; X86PROF_WARM=1
        // keeps it, to measure answering from it)
        if (!warm_passes) reader.drop_kept();
#endif
        for (const Chunk& c : chunks) {
            // (a copy per pass: a new buffer, so no parse is kept from the pass before -- cold, as Compare3 measures)
            const std::vector<std::uint8_t> copy = c.bytes;
            sl::Instruction i;
#ifndef X86PROF_BASE
            if (mode == "detail") {   // (each instruction from its own few bytes, as the Capstone API's provider asks)
                for (std::size_t at = 0; at < copy.size();) {
                    const sl::Detail d = reader.detail(copy.data() + at, std::min<std::size_t>(16, copy.size() - at), c.base + at, c.base + at);
                    at += d.instruction.length ? d.instruction.length : 1;
                    ++count;
                }
                continue;
            }
#endif
            for (std::size_t at = 0; at < copy.size();) {
                AT(copy.data(), copy.size(), c.base, c.base + at, i);
                at += i.length ? i.length : 1;
                ++count;
            }
        }
    };
    if (mode == "dump") {   // every instruction as read, one per line: to compare two builds' output
        const char* dump = std::getenv("X86PROF_DUMP");
        std::FILE* out = dump != nullptr ? std::fopen(dump, "wb") : nullptr;
        if (out == nullptr) { std::fprintf(stderr, "set X86PROF_DUMP to the output file\n"); return 2; }
        std::size_t n = 0;
        for (const Chunk& c : chunks)
            for (std::size_t at = 0; at < c.bytes.size();) {
                const sl::Instruction i = reader.at(c.bytes.data(), c.bytes.size(), c.base, c.base + at);
                std::fprintf(out, "%llx %zu %s %s %d %s%llx\n", (unsigned long long)i.address, i.length, i.mnemonic.c_str(), i.operands.c_str(),
                             static_cast<int>(i.flow), i.target ? "" : "-", (unsigned long long)i.target.value_or(0));
                at += i.length ? i.length : 1;
                ++n;
            }
        std::fclose(out);
        std::printf("%zu instructions written\n", n);
        return 0;
    }
    if (mode == "check") {   // the description's tables against its runtime: every instruction of the files, then random bytes
        std::size_t n = 0, differ = 0, unread = 0;
        auto check = [&](const std::uint8_t* code, std::size_t size, std::uint64_t base, std::uint64_t address) {
            reader.use_tables(true);
            const sl::Instruction a = reader.at(code, size, base, address);
            reader.use_tables(false);
            const sl::Instruction b = reader.at(code, size, base, address);
            ++n;
            unread += b.length == 0;
            if (a.length != b.length || a.mnemonic != b.mnemonic || a.operands != b.operands || a.flow != b.flow || a.target != b.target) {
                if (++differ <= 40) {
                    std::printf("%llx:", (unsigned long long)address);
                    for (std::size_t k = address - base; k < address - base + 15 && k < size; ++k) std::printf(" %02x", code[k]);
                    std::printf("\n   tables  %zu %s %s | %d %llx\n   runtime %zu %s %s | %d %llx\n", a.length, a.mnemonic.c_str(), a.operands.c_str(), (int)a.flow,
                                (unsigned long long)a.target.value_or(~0ull), b.length, b.mnemonic.c_str(), b.operands.c_str(), (int)b.flow, (unsigned long long)b.target.value_or(~0ull));
                }
            }
            return b.length;
        };
        for (const Chunk& c : chunks)
            for (std::size_t at = 0; at < c.bytes.size();) {
                const std::size_t length = check(c.bytes.data(), c.bytes.size(), c.base, c.base + at);
                at += length ? length : 1;
            }
        const std::size_t files_differ = differ, files_asked = reader.asked_runtime();
        std::printf("the files: %zu instructions, %zu of them none, %zu the tables did not know, %zu differ\n", n, unread, files_asked, differ);
        n = unread = differ = 0;
        std::mt19937_64 random(1);
        const std::size_t kRandom = 3000000;
        std::vector<std::uint8_t> noise(1u << 20);
        for (std::size_t done = 0; done < kRandom;) {
            for (std::size_t k = 0; k + 8 <= noise.size(); k += 8) {
                const std::uint64_t v = random();
                std::memcpy(&noise[k], &v, 8);
            }
            // (one in four begins with the prefixes and escapes that lead to the rarer tables)
            static const std::uint8_t lead[] = {0x0F, 0x66, 0xF2, 0xF3, 0xC4, 0xC5, 0x62, 0x67, 0x48, 0x4C, 0x41, 0xF0, 0x64, 0x2E, 0xD9, 0xDF};
            for (std::size_t k = 0; k + 2 < noise.size(); k += 4) if (noise[k] < 128) noise[k] = lead[noise[k] & 15];
            for (std::size_t at = 0; at < noise.size() && done < kRandom; at += 1 + (noise[at] & 3), ++done) check(noise.data(), noise.size(), 0x10000000, 0x10000000 + at);
        }
        std::printf("random bytes: %zu instructions, %zu of them none, %zu the tables did not know, %zu differ\n", n, unread, reader.asked_runtime() - files_asked, differ);
        return files_differ + differ != 0;
    }
#ifndef X86PROF_BASE
    if (mode == "dcheck") {   // details made from kept ones against the runtime's: the files' instructions, each also with other numbers in it
        std::size_t n = 0, differ = 0;
        std::mt19937_64 random(1);
        const auto check = [&](const std::uint8_t* code, std::size_t size, std::uint64_t address) {
            reader.use_tables(true);
            const sl::Detail a = reader.detail(code, size, address, address);
            reader.use_tables(false);
            const sl::Detail b = reader.detail(code, size, address, address);
            ++n;
            if (!sl::same(a, b) && ++differ <= 20) {
                for (std::size_t k = 0; k < b.instruction.length; ++k) std::printf(" %02x", code[k]);
                std::printf(" %s %s\n", b.instruction.mnemonic.c_str(), b.instruction.operands.c_str());
            }
            return b.instruction.length;
        };
        for (const Chunk& c : chunks)
            for (std::size_t at = 0; at + 16 <= c.bytes.size();) {
                std::uint8_t code[16];
                std::memcpy(code, &c.bytes[at], 16);
                const std::size_t length = check(code, 16, c.base + at);
                if (length > 1) {
                    for (std::size_t k = 1 + random() % (length - 1); k < length; ++k) code[k] = static_cast<std::uint8_t>(random() >> 9);
                    check(code, 16, c.base + at);
                }
                at += length ? length : 1;
            }
        std::printf("%zu details compared, %zu of them read by the runtime (or learned from it), %zu differ\n", n, reader.details_read() - n, differ);
        return differ != 0;
    }
#endif
    std::size_t warm = 0;
    walk(warm);

    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    SymInitialize(GetCurrentProcess(), nullptr, TRUE);
    HANDLE self = nullptr;
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &self, 0, FALSE, DUPLICATE_SAME_ACCESS);
    Sampler sampler;
    const bool profile = std::getenv("X86PROF_NOSAMPLE") == nullptr;
    std::vector<double> times;
    std::size_t count = 0;
    for (int run = 0; run < 5; ++run) {
        if (run == 4 && profile) sampler.start(self);
        count = 0;
        const auto t0 = std::chrono::steady_clock::now();
        walk(count);
        times.push_back(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    }
    if (profile) sampler.finish();
    std::vector<double> sorted = times;
    std::sort(sorted.begin(), sorted.end());
    const double median = sorted[2];
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::printf("%d-bit %s: %zu bytes, %zu instructions, median %.4f s = %.2f M insn/s (min %.4f max %.4f; the last run sampled)\n", bits, mode.c_str(), total,
                count, median, count / median / 1e6, sorted.front(), sorted.back());
    if (!profile) return 0;

    std::unordered_map<DWORD64, std::string> names;
    std::map<std::string, std::size_t> self_hits, incl_hits;
    for (std::size_t k = 0; k < sampler.taken; ++k) {
        const DWORD64* st = &sampler.frames[k * Sampler::kDepth];
        if (sampler.depths[k] == 0) continue;
        ++self_hits[name_of(st[0], names)];
        std::set<std::string> seen;
        for (std::size_t d = 0; d < sampler.depths[k]; ++d) seen.insert(name_of(st[d], names));
        for (const std::string& n : seen) ++incl_hits[n];
    }
    auto print = [&](const char* title, const std::map<std::string, std::size_t>& hits) {
        std::vector<std::pair<std::size_t, std::string>> v;
        for (const auto& [n, c] : hits) v.emplace_back(c, n);
        std::sort(v.rbegin(), v.rend());
        std::printf("\n%s (%zu samples)\n", title, sampler.taken);
        for (std::size_t i = 0; i < v.size() && i < 45; ++i)
            std::printf("  %5.1f%%  %s\n", 100.0 * v[i].first / sampler.taken, v[i].second.substr(0, 150).c_str());
    };
    print("exclusive", self_hits);
    print("inclusive", incl_hits);
}
