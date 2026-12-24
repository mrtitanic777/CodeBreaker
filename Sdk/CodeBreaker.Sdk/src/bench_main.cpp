// sdk/bench_main.cpp -- cb_sdk_bench <checkout> <state folder>: each SDK call timed against the internal call it wraps (docs/sdk/README.md, Versioning and proof,
// "the SDK may not add measurable cost"). Every pair runs the same work; a time is the fastest of several rounds, per call.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <functional>
#include <string>
#include <vector>

#include "cb/binary.h"
#include "cb/cb.h"
#include "cb/decompile.h"
#include "cb/disasm.h"
#include "cb/emulate.h"
#include "cb/judge.h"
#include "cb/l2.h"
#include "cb/translate.h"
#include "base/config.hpp"
#include "core/arena.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "decompile/decompiler.hpp"
#include "decompile/engine/pcode_emulator.hh"
#include "engine/pipeline.hpp"
#include "translate/capability.hpp"
#include "l2/ir.hpp"
#include "l2/l2.hpp"
#include "verify/translate/translate_file.hpp"
#include "engine/lane_kit.hpp"
#include "formats/inspect.hpp"
#include "formats/pe.hpp"
#include "formats/pe_functions.hpp"
#include "sdk/runtime.hpp"
#include "source/processors.hpp"

namespace {

// The fastest round of `rounds` of each of two bodies, as microseconds per call; each round is `calls` calls, and the two take turns,
// so a machine that is busier for a while slows both alike.
std::pair<double, double> bench_pair(int rounds, int calls, const std::function<void()>& sdk, const std::function<void()>& internal) {
    double best_sdk = 1e300, best_internal = 1e300;
    auto round = [&](const std::function<void()>& body) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < calls; ++i) body();
        return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / calls;
    };
    for (int r = 0; r < rounds; ++r) {
        best_sdk = std::min(best_sdk, round(sdk));
        best_internal = std::min(best_internal, round(internal));
    }
    return {best_sdk, best_internal};
}

void bench_row(const char* what, double sdk, double internal) {
    std::printf("%-44s %12.2f us %12.2f us %+8.1f%%\n", what, sdk, internal, (sdk - internal) / internal * 100.0);
}

// Every node under a document's root, through the SDK's records, and through the tree itself.
std::size_t bench_walk_sdk(const cb_l2_node* n) {
    std::size_t count = 1;
    (void)cb_l2_node_kind(n);
    (void)cb_l2_node_name(n);
    for (std::size_t i = 0, k = cb_l2_node_child_count(n); i < k; ++i) count += bench_walk_sdk(cb_l2_node_child(n, i));
    return count;
}
std::size_t bench_walk_ir(const cb::translate::ir::Node* n) {
    std::size_t count = 1;
    (void)cb::translate::ir::kind_name(*n);
    for (const cb::translate::ir::Node* c : cb::translate::ir::children(*n)) count += bench_walk_ir(c);
    return count;
}

void bench_ok(cb_status s, const char* what) {
    if (s != CB_OK) {
        std::fprintf(stderr, "%s: %s\n", what, cb_last_error());
        std::exit(1);
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: cb_sdk_bench <checkout> <state folder>\n");
        return 2;
    }
    try {
        const std::string checkout = argv[1], state = argv[2];
        cb_init_options o = CB_INIT_OPTIONS_INIT;
        o.data_root = checkout.c_str();
        o.state_dir = state.c_str();
        bench_ok(cb_init(&o), "cb_init");
        const std::filesystem::path testdata = cb::fs::from_text(checkout) / "Drivers" / "Formats" / "tests" / "testdata";
        std::printf("%-44s %15s %15s %9s\n", "call (per call, fastest of rounds)", "SDK", "internal", "cost");

        for (const char* name : {"lz32.dll", "lzexpand.dll"}) {
            const std::string path = cb::fs::to_text(testdata / name);
            const std::filesystem::path file = cb::fs::from_text(path);   // (the internal call is given the path the SDK makes of the text)
            const auto [sdk, internal] = bench_pair(7, 200, [&] {
                cb_binary* b = nullptr;
                bench_ok(cb_binary_open(path.c_str(), &b), "cb_binary_open");
                cb_binary_close(b);
            }, [&] { (void)cb::formats::inspect::describe(file); });
            bench_row((std::string("cb_binary_open + close: ") + name + " / describe").c_str(), sdk, internal);
        }

        // from memory, and the functions found by analysis (each round a fresh binary: a binary is analyzed once)
        {
            const cb::Bytes lz_bytes = cb::fs::read_file(testdata / "lz32.dll");
            const auto [sdk_mem, int_mem] = bench_pair(7, 200, [&] {
                cb_binary* b = nullptr;
                bench_ok(cb_binary_open_memory(lz_bytes.data(), lz_bytes.size(), "lz32.dll", &b), "cb_binary_open_memory");
                cb_binary_close(b);
            }, [&] { (void)cb::formats::inspect::describe(cb::Bytes(lz_bytes), "lz32.dll"); });
            bench_row("cb_binary_open_memory + close: lz32 / describe", sdk_mem, int_mem);
            const auto [sdk_an, int_an] = bench_pair(7, 20, [&] {
                cb_binary* b = nullptr;
                bench_ok(cb_binary_open_memory(lz_bytes.data(), lz_bytes.size(), "lz32.dll", &b), "cb_binary_open_memory");
                bench_ok(cb_binary_analyze(b, nullptr, nullptr), "cb_binary_analyze");
                cb_binary_close(b);
            }, [&] {
                (void)cb::formats::inspect::describe(cb::Bytes(lz_bytes), "lz32.dll");
                (void)cb::formats::pe_functions::function_spans(cb::formats::pe::Image::parse(cb::Bytes(lz_bytes), "lz32.dll"));
            });
            bench_row("open_memory + cb_binary_analyze: lz32 / describe + function_spans", sdk_an, int_an);
        }

        // 4 KB of lz32.dll's code, as x86-32
        cb_binary* lz = nullptr;
        bench_ok(cb_binary_open(cb::fs::to_text(testdata / "lz32.dll").c_str(), &lz), "cb_binary_open");
        std::size_t n = 0;
        const cb_section* sections = cb_binary_sections(lz, &n);
        const cb::Bytes file = cb::fs::read_file(testdata / "lz32.dll");
        const cb_section* text = std::find_if(sections, sections + n, [](const cb_section& s) { return s.code != 0; });
        const std::size_t size = std::min<std::size_t>(4096, static_cast<std::size_t>(text->file_size));
        const std::uint8_t* code = file.data() + text->file_offset;
        const cb::source::processors::Processor& x86 = cb::source::processors::find("x86-32");
        const auto [sdk_dis, int_dis] = bench_pair(7, 50, [&] {
            cb_instructions* list = nullptr;
            bench_ok(cb_disasm("x86-32", code, size, text->address.offset, 0, &list), "cb_disasm");
            cb_instructions_free(list);
        }, [&] { (void)cb::source::processors::read_instructions(x86, cb::ByteView(code, size), text->address.offset, 0); });
        bench_row("cb_disasm: 4 KB of x86-32 / read_instructions", sdk_dis, int_dis);

        // decompiling, warm (the first call fills the cache; every timed call after it reads it, as both sides do)
        const std::filesystem::path lz_file = cb::fs::from_text(cb_binary_path(lz));
        const cb_function* f = nullptr;
        bench_ok(cb_binary_function_find(lz, "LZCopy", &f), "cb_binary_function_find");
        cb_string c{nullptr, 0};
        bench_ok(cb_function_decompile(f, nullptr, &c), "cb_function_decompile");
        cb_string_free(&c);
        cb::decompile::decompiler::Decompiler& d = cb::sdk_impl::kit().decompiler();
        const std::vector<cb::decompile::decompiler::Va> starts{static_cast<cb::decompile::decompiler::Va>(cb_function_address(f).offset)};
        const auto [sdk_fn, int_fn] = bench_pair(5, 2, [&] {
            cb_string s{nullptr, 0};
            bench_ok(cb_function_decompile(f, nullptr, &s), "cb_function_decompile");
            cb_string_free(&s);
        }, [&] { (void)d.compilable32(lz_file, starts); });
        bench_row("cb_function_decompile: LZCopy / compilable32", sdk_fn, int_fn);
        (void)d.as_c(lz_file);
        const auto [sdk_mod, int_mod] = bench_pair(5, 1, [&] {
            cb_binary* b = nullptr;
            bench_ok(cb_binary_open(cb_binary_path(lz), &b), "cb_binary_open");
            cb_string s{nullptr, 0};
            bench_ok(cb_module_decompile(b, nullptr, &s, nullptr), "cb_module_decompile");
            cb_string_free(&s);
            cb_binary_close(b);
        }, [&] {
            (void)cb::formats::inspect::describe(lz_file);
            (void)d.as_c(lz_file);
        });
        bench_row("open + cb_module_decompile: lz32 / describe + as_c", sdk_mod, int_mod);

        // ---- SDK 0.3 ----
        // the emulator: a Z80 counting BC down from 10000 (LD BC,2710 / loop: DEC BC / LD A,B / OR C / JR NZ,loop / HALT), warm
        {
            const std::uint8_t z80[] = {0x01, 0x10, 0x27, 0x0B, 0x78, 0xB1, 0x20, 0xFB, 0x76};
            const std::uint64_t halt = 0x0008;
            cb_cpu* cpu = nullptr;
            bench_ok(cb_cpu_create("z80", &cpu), "cb_cpu_create");
            bench_ok(cb_cpu_load(cpu, 0, z80, sizeof z80), "cb_cpu_load");
            const std::filesystem::path sla = cb::source::processors::languages() / "z80exact.sla";
            cb::decompile::sleigh::Emulator emu(sla, {});
            emu.load(0, z80, sizeof z80);
            const auto [sdk_run, int_run] = bench_pair(7, 5, [&] {
                bench_ok(cb_cpu_set_pc(cpu, 0), "cb_cpu_set_pc");
                cb_cpu_run_result r{};
                bench_ok(cb_cpu_run(cpu, 1000000, &halt, &r), "cb_cpu_run");
            }, [&] {
                emu.setPc(0);
                emu.addStop(halt);
                (void)emu.run(1000000);
                emu.clearStops();
            });
            bench_row("cb_cpu_run: 40,001 Z80 steps / Emulator::run", sdk_run, int_run);
            cb_cpu_free(cpu);
            const auto [sdk_make, int_make] = bench_pair(5, 3, [&] {
                cb_cpu* c = nullptr;
                bench_ok(cb_cpu_create("z80", &c), "cb_cpu_create");
                cb_cpu_free(c);
            }, [&] { cb::decompile::sleigh::Emulator e(sla, {}); });
            bench_row("cb_cpu_create + free: z80 / Emulator(sla)", sdk_make, int_make);
        }

        // L2: a C# program's document read and walked
        {
            const std::string sieve = cb::fs::read_text(cb::fs::from_text(checkout) / "Subsystems" / "Language" / "tests" / "testdata" / "csharp_sieve.l2.json");
            const auto [sdk_l2, int_l2] = bench_pair(7, 20, [&] {
                cb_l2_doc* doc = nullptr;
                bench_ok(cb_l2_read(sieve.data(), sieve.size(), &doc), "cb_l2_read");
                (void)bench_walk_sdk(cb_l2_root(doc));
                cb_l2_free(doc);
            }, [&] {
                cb::Arena arena;
                const cb::Json parsed = cb::json::parse(sieve);
                std::vector<cb::translate::ir::Node*> units;
                for (const cb::Json& u : parsed) units.push_back(cb::translate::l2::from_json(arena, u));
                (void)bench_walk_ir(cb::translate::l2::module_node(arena, units));
            });
            bench_row("cb_l2_read + walk: csharp_sieve / from_json + walk", sdk_l2, int_l2);
            // a decompiled function's document, warm
            cb_l2_doc* warm = nullptr;
            bench_ok(cb_l2_open_function(f, nullptr, &warm), "cb_l2_open_function");
            cb_l2_free(warm);
            const std::filesystem::path outdir = cb::fs::from_text(state) / "l2" / "lz32.dll";
            const auto [sdk_of, int_of] = bench_pair(5, 2, [&] {
                cb_l2_doc* doc = nullptr;
                bench_ok(cb_l2_open_function(f, nullptr, &doc), "cb_l2_open_function");
                cb_l2_free(doc);
            }, [&] { (void)d.raw(lz_file, starts, outdir); });
            bench_row("cb_l2_open_function: LZCopy / Decompiler::raw", sdk_of, int_of);
        }
        cb_binary_close(lz);

        // the judge, warm (the store holds every verdict: what a second run of a program costs). Needs CB_OPENWATCOM.
        if (cb::env::get("CB_OPENWATCOM")) {
            const std::string lz_path = cb::fs::to_text(testdata / "lz32.dll");
            cb_binary* first = nullptr;
            bench_ok(cb_binary_open(lz_path.c_str(), &first), "cb_binary_open");
            bench_ok(cb_module_judge(first, nullptr, nullptr), "cb_module_judge");
            cb_binary_close(first);
            const cb::engine::pipeline::Environment env{.config = cb::config::Config::load(cb::fs::from_text(checkout)), .corpus = nullptr, .workers = false};
            const auto [sdk_j, int_j] = bench_pair(3, 1, [&] {
                cb_binary* b = nullptr;
                bench_ok(cb_binary_open(lz_path.c_str(), &b), "cb_binary_open");
                bench_ok(cb_module_judge(b, nullptr, nullptr), "cb_module_judge");
                cb_binary_close(b);
            }, [&] {
                (void)cb::formats::inspect::describe(cb::fs::from_text(lz_path));
                (void)cb::engine::pipeline::judge(env, cb::fs::from_text(lz_path));
            });
            bench_row("open + cb_module_judge: lz32 warm / describe + judge", sdk_j, int_j);
        } else {
            std::printf("%-44s (skipped: set CB_OPENWATCOM)\n", "cb_module_judge");
        }

        // a translation, proved (Python to C++17: CPython and the C++ built and run). CB_BENCH_PY names the .py file.
        if (const auto py = cb::env::get("CB_BENCH_PY")) {
            const cb::translate::capability::Path* path = cb::translate::capability::find_path("python", "cpp17");
            const std::filesystem::path out = cb::fs::from_text(state) / "bench-translate";
            const auto [sdk_t, int_t] = bench_pair(2, 1, [&] {
                cb_translation* t = nullptr;
                bench_ok(cb_file_translate(py->c_str(), "cpp17", cb::fs::to_text(out / "sdk").c_str(), nullptr, &t), "cb_file_translate");
                cb_translation_free(t);
            }, [&] {
                const std::filesystem::path work = cb::fs::from_text(state) / "bench-translate-work";
                (void)cb::translate::translate_file::run(*path, cb::fs::from_text(*py), out / "internal", work,
                                                         {.config = cb::config::Config::load(cb::fs::from_text(checkout)), .observer = {}});
                std::error_code ec;
                std::filesystem::remove_all(work, ec);
            });
            bench_row("cb_file_translate: python -> cpp17 / translate_file::run", sdk_t, int_t);
            std::error_code ec;
            std::filesystem::remove_all(out, ec);
        } else {
            std::printf("%-44s (skipped: set CB_BENCH_PY to a .py file)\n", "cb_file_translate");
        }
        cb_shutdown();
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "cb_sdk_bench: %s\n", e.what());
        return 1;
    }
}
