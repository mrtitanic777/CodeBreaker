// sdk/sdk_engines_test.cpp -- the calls of SDK 0.3 (emulate.h, l2.h, translate.h, judge.h) on small inputs: what each returns and
// what it says when it fails. The long runs (a module judged, a file translated and proved) are the samples' (tools\sdk\samples.cmd).
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "build/own_tools.hpp"
#include "cb/binary.h"
#include "cb/cb.h"
#include "cb/emulate.h"
#include "cb/judge.h"
#include "cb/l2.h"
#include "cb/translate.h"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "toolchain/watcom.hpp"

#ifndef SDK_REQUIRE
#define SDK_REQUIRE(...)                                             \
    do {                                                             \
        const bool sdk_require_ok_ = static_cast<bool>(__VA_ARGS__); \
        CB_CHECK(sdk_require_ok_ && #__VA_ARGS__);                   \
        if (!sdk_require_ok_) return;                                \
    } while (0)
#endif

namespace {

namespace stdfs = std::filesystem;

std::string eng_testdata(std::string_view name) { return cb::fs::to_text(cb::testing::data_path("formats/testdata/" + std::string(name))); }
bool eng_says(std::string_view words) { return std::string_view(cb_last_error()).find(words) != std::string_view::npos; }

// cb_init over the checkout with a state folder of its own, the process's settings put back afterwards (sdk_test.cpp's SdkSession).
class EngSession {
public:
    EngSession()
        : state_("cb-sdk-eng"),
          keep_{{"CB_CHECKOUT_ROOT", cb::env::get("CB_CHECKOUT_ROOT")}, {"CB_STATE", cb::env::get("CB_STATE")},
                {"CB_KNOWLEDGE_DB", cb::env::get("CB_KNOWLEDGE_DB")},   {"CB_LANGUAGES_DIR", cb::env::get("CB_LANGUAGES_DIR")},
                {"CB_DECOMPILER_BIN", cb::env::get("CB_DECOMPILER_BIN")}, {"CB_THIRD_PARTY_BIN", cb::env::get("CB_THIRD_PARTY_BIN")}} {
        const std::string root = cb::fs::to_text(stdfs::path(CB_SOURCE_DIR).parent_path());
        const std::string state = cb::fs::to_text(state_.path());
        cb_init_options o = CB_INIT_OPTIONS_INIT;
        o.data_root = root.c_str();
        o.state_dir = state.c_str();
        status_ = cb_init(&o);
    }
    ~EngSession() {
        if (status_ == CB_OK) cb_shutdown();
    }
    cb_status status() const { return status_; }

private:
    cb::fs::ScopedTempDir state_;
    cb::fs::ScopedEnv keep_[6];
    cb_status status_ = CB_ERROR_INTERNAL;
};

struct EngWrites {
    std::vector<std::uint64_t> addresses;
    std::vector<std::uint64_t> values;
    std::string spaces;
};
void eng_on_write(void* user, const char* space, std::uint64_t address, std::uint32_t size, std::uint64_t value) {
    auto* w = static_cast<EngWrites*>(user);
    w->addresses.push_back(address);
    w->values.push_back(value);
    if (w->spaces.empty()) w->spaces = space;
    (void)size;
}
void eng_on_trace(void* user, cb_cpu*, std::uint64_t) { ++*static_cast<int*>(user); }

}  // namespace

CB_TEST("sdk.emulate", [] {
    cb_cpu* cpu = nullptr;
    CB_CHECK_EQ(cb_cpu_create("z80", &cpu), CB_ERROR_NOT_INITIALIZED);
    EngSession s;
    SDK_REQUIRE(s.status() == CB_OK);
    CB_CHECK_EQ(cb_cpu_create("no-such-cpu", &cpu), CB_ERROR_NOT_FOUND);
    CB_CHECK(cpu == nullptr && eng_says("cb_arch_list"));
    CB_CHECK_EQ(cb_cpu_create(nullptr, &cpu), CB_ERROR_INVALID_ARGUMENT);

    // the 6502: LDX #5 / loop: TXA / STA $0200,X / DEX / BNE loop / BRK
    const std::uint8_t code[] = {0xA2, 0x05, 0x8A, 0x9D, 0x00, 0x02, 0xCA, 0xD0, 0xF9, 0x00};
    SDK_REQUIRE(cb_cpu_create("6502", &cpu) == CB_OK);
    CB_CHECK_EQ(std::string_view(cb_cpu_arch(cpu)), std::string_view("6502"));
    CB_CHECK_EQ(cb_cpu_load(cpu, 0x8000, code, sizeof code), CB_OK);
    CB_CHECK_EQ(cb_cpu_set_pc(cpu, 0x8000), CB_OK);
    CB_CHECK_EQ(cb_cpu_pc(cpu), std::uint64_t{0x8000});
    EngWrites writes;
    int traced = 0;
    CB_CHECK_EQ(cb_cpu_watch_writes(cpu, eng_on_write, &writes), CB_OK);
    CB_CHECK_EQ(cb_cpu_trace(cpu, eng_on_trace, &traced), CB_OK);
    cb_cpu_stop stop = CB_CPU_ERROR;
    CB_CHECK_EQ(cb_cpu_step(cpu, &stop), CB_OK);
    CB_CHECK_EQ(stop, CB_CPU_RAN);
    std::uint64_t x = 0;
    CB_CHECK_EQ(cb_cpu_reg_get(cpu, "X", &x), CB_OK);
    CB_CHECK_EQ(x, std::uint64_t{5});
    const std::uint64_t brk = 0x8009;
    cb_cpu_run_result r{};
    CB_CHECK_EQ(cb_cpu_run(cpu, 1000, &brk, &r), CB_OK);
    CB_CHECK_EQ(r.steps, std::uint64_t{20});
    CB_CHECK_EQ(r.stop, static_cast<std::uint32_t>(CB_CPU_AT_STOP));
    CB_CHECK_EQ(cb_cpu_steps(cpu), std::uint64_t{21});
    CB_CHECK_EQ(traced, 21);
    CB_CHECK(writes.addresses == (std::vector<std::uint64_t>{0x205, 0x204, 0x203, 0x202, 0x201}));
    CB_CHECK(writes.values == (std::vector<std::uint64_t>{5, 4, 3, 2, 1}));
    CB_CHECK_EQ(writes.spaces, std::string("RAM"));   // (as the 6502 description names it)
    std::uint8_t mem[3] = {};
    CB_CHECK_EQ(cb_cpu_read(cpu, 0x0201, mem, sizeof mem), CB_OK);
    CB_CHECK(mem[0] == 1 && mem[1] == 2 && mem[2] == 3);
    // a run with no stop goes the steps asked for; the watch and the trace are switched off
    CB_CHECK_EQ(cb_cpu_watch_writes(cpu, nullptr, nullptr), CB_OK);
    CB_CHECK_EQ(cb_cpu_trace(cpu, nullptr, nullptr), CB_OK);
    CB_CHECK_EQ(cb_cpu_set_pc(cpu, 0x8000), CB_OK);
    CB_CHECK_EQ(cb_cpu_run(cpu, 3, nullptr, &r), CB_OK);
    CB_CHECK(r.steps == 3 && r.stop == CB_CPU_RAN && traced == 21 && writes.addresses.size() == 5);
    // registers
    std::size_t n = 0;
    const cb_register* regs = cb_cpu_registers(cpu, &n);
    bool has_a = false;
    for (std::size_t i = 0; i < n; ++i) has_a = has_a || std::string_view(regs[i].name) == "A";
    CB_CHECK(n > 3 && has_a);
    CB_CHECK_EQ(cb_cpu_reg_set(cpu, "A", 0x1234), CB_OK);
    std::uint64_t a = 0;
    CB_CHECK_EQ(cb_cpu_reg_get(cpu, "A", &a), CB_OK);
    CB_CHECK_EQ(a, std::uint64_t{0x34});   // (cut to the register's 8 bits)
    CB_CHECK_EQ(cb_cpu_reg_get(cpu, "NOPE", &a), CB_ERROR_NOT_FOUND);
    CB_CHECK(eng_says("cb_cpu_registers"));
    CB_CHECK_EQ(cb_cpu_reg_set(cpu, "NOPE", 1), CB_ERROR_NOT_FOUND);
    CB_CHECK_EQ(cb_cpu_load(cpu, 0, nullptr, 1), CB_ERROR_INVALID_ARGUMENT);
    CB_CHECK_EQ(cb_cpu_read(cpu, 0, nullptr, 1), CB_ERROR_INVALID_ARGUMENT);
    cb_cpu_free(cpu);
    // NULL handles
    CB_CHECK_EQ(cb_cpu_step(nullptr, &stop), CB_ERROR_INVALID_ARGUMENT);
    CB_CHECK_EQ(cb_cpu_run(nullptr, 1, nullptr, &r), CB_ERROR_INVALID_ARGUMENT);
    CB_CHECK_EQ(cb_cpu_pc(nullptr), std::uint64_t{0});
    CB_CHECK_EQ(std::string_view(cb_cpu_arch(nullptr)), std::string_view(""));
    CB_CHECK(cb_cpu_registers(nullptr, &n) == nullptr && n == 0);
    cb_cpu_free(nullptr);
});

CB_TEST("sdk.l2", [] {
    cb_l2_doc* doc = nullptr;
    const std::string text = R"({"node":"Block","stmts":[{"node":"Return","expr":{"node":"Lit","type":{"kind":"i32"},"value":42}}]})";
    SDK_REQUIRE(cb_l2_read(text.data(), text.size(), &doc) == CB_OK);   // (no cb_init needed)
    const cb_l2_node* root = cb_l2_root(doc);
    CB_CHECK_EQ(std::string_view(cb_l2_node_kind(root)), std::string_view("Block"));
    CB_CHECK_EQ(cb_l2_node_category(root), CB_L2_STATEMENT);
    SDK_REQUIRE(cb_l2_node_child_count(root) == 1);
    const cb_l2_node* ret = cb_l2_node_child(root, 0);
    CB_CHECK(cb_l2_node_child(root, 1) == nullptr);
    CB_CHECK(cb_l2_node_child(root, 0) == ret);   // (one record per node)
    const cb_l2_node* lit = cb_l2_node_child(ret, 0);
    CB_CHECK_EQ(std::string_view(cb_l2_node_kind(lit)), std::string_view("Lit"));
    CB_CHECK_EQ(cb_l2_node_category(lit), CB_L2_EXPRESSION);
    CB_CHECK_EQ(std::string_view(cb_l2_node_type(lit)), std::string_view("i32"));
    CB_CHECK_EQ(std::string_view(cb_l2_node_name(lit)), std::string_view(""));
    CB_CHECK_EQ(cb_l2_node_line(lit), 0u);
    cb_string json{nullptr, 0};
    CB_CHECK_EQ(cb_l2_write(doc, lit, &json), CB_OK);
    CB_CHECK(json.data != nullptr && std::string_view(json.data).find("42") != std::string_view::npos);
    cb_string_free(&json);
    CB_CHECK_EQ(cb_l2_write(doc, nullptr, &json), CB_OK);
    cb_l2_doc* again = nullptr;
    SDK_REQUIRE(cb_l2_read(json.data, json.size, &again) == CB_OK);
    CB_CHECK_EQ(cb_l2_write(again, lit, &json), CB_ERROR_INVALID_ARGUMENT);   // (a node of another document)
    cb_string second{nullptr, 0};
    CB_CHECK_EQ(cb_l2_write(again, nullptr, &second), CB_OK);
    cb_string first{nullptr, 0};
    CB_CHECK_EQ(cb_l2_write(doc, nullptr, &first), CB_OK);
    CB_CHECK_EQ(std::string(second.data), std::string(first.data));
    cb_string_free(&first);
    cb_string_free(&second);
    cb_string_free(&json);
    cb_l2_free(again);
    cb_l2_free(doc);

    // errors, and a front end's units (a JSON array) as the Module that holds them, with names and lines
    CB_CHECK_EQ(cb_l2_read("{not json", 9, &doc), CB_ERROR_FORMAT);
    CB_CHECK(doc == nullptr);
    CB_CHECK_EQ(cb_l2_read(R"({"node":"NoSuchKind"})", 21, &doc), CB_ERROR_FORMAT);
    CB_CHECK_EQ(cb_l2_read(nullptr, 0, &doc), CB_ERROR_INVALID_ARGUMENT);
    const std::string sieve = cb::fs::read_text(stdfs::path(CB_SOURCE_DIR).parent_path() / "subsystems" / "Language" / "tests" / "testdata" / "csharp_sieve.l2.json");
    SDK_REQUIRE(cb_l2_read(sieve.data(), sieve.size(), &doc) == CB_OK);
    root = cb_l2_root(doc);
    CB_CHECK_EQ(std::string_view(cb_l2_node_kind(root)), std::string_view("Module"));
    const cb_l2_node* unit = cb_l2_node_child(root, 0);
    const cb_l2_node* program = cb_l2_node_child(unit, 0);
    CB_CHECK_EQ(std::string_view(cb_l2_node_kind(program)), std::string_view("ClassDecl"));
    CB_CHECK_EQ(std::string_view(cb_l2_node_name(program)), std::string_view("Program"));
    CB_CHECK_EQ(cb_l2_node_line(program), 8u);
    CB_CHECK_EQ(cb_l2_node_category(program), CB_L2_DECLARATION);
    cb_l2_free(doc);
    CB_CHECK(cb_l2_root(nullptr) == nullptr && cb_l2_node_child_count(nullptr) == 0 && std::string_view(cb_l2_node_kind(nullptr)).empty());

    // a decompiled function's document
    EngSession s;
    SDK_REQUIRE(s.status() == CB_OK);
    cb_binary* lz = nullptr;
    SDK_REQUIRE(cb_binary_open(eng_testdata("lz32.dll").c_str(), &lz) == CB_OK);
    const cb_function* f = nullptr;
    SDK_REQUIRE(cb_binary_function_find(lz, "LZCopy", &f) == CB_OK);
    SDK_REQUIRE(cb_l2_open_function(f, nullptr, &doc) == CB_OK);
    cb_binary_close(lz);   // (the document does not need the binary)
    root = cb_l2_root(doc);
    CB_CHECK_EQ(cb_l2_node_category(root), CB_L2_DECLARATION);
    CB_CHECK(cb_l2_node_child_count(root) > 0);
    cb_l2_free(doc);
    cb_binary* ne = nullptr;
    SDK_REQUIRE(cb_binary_open(eng_testdata("lzexpand.dll").c_str(), &ne) == CB_OK);
    SDK_REQUIRE(cb_binary_function_find(ne, "LZCOPY", &f) == CB_OK);
    CB_CHECK_EQ(cb_l2_open_function(f, nullptr, &doc), CB_ERROR_UNSUPPORTED);
    CB_CHECK(doc == nullptr && eng_says("32-bit x86"));
    cb_binary_close(ne);
});

CB_TEST("sdk.translate", [] {
    std::size_t n = 0;
    const cb_language* langs = cb_language_list(&n);
    bool python = false, cpp17 = false;
    for (std::size_t i = 0; i < n; ++i) {
        if (std::string_view(langs[i].id) == "python") python = langs[i].reads == 1 && std::string_view(langs[i].extensions).find(".py") != std::string_view::npos;
        if (std::string_view(langs[i].id) == "cpp17") cpp17 = langs[i].writes == 1;
    }
    CB_CHECK(python && cpp17);
    const cb_translate_path* paths = cb_translate_path_list(&n);
    bool py_cpp = false;
    for (std::size_t i = 0; i < n; ++i)
        if (std::string_view(paths[i].from) == "python" && std::string_view(paths[i].to) == "cpp17")
            py_cpp = std::string_view(paths[i].needs).find("python") != std::string_view::npos && paths[i].proof[0] != '\0';
    CB_CHECK(py_cpp);

    cb_translation* t = nullptr;
    CB_CHECK_EQ(cb_file_translate("x.py", "cpp17", "out", nullptr, &t), CB_ERROR_NOT_INITIALIZED);
    EngSession s;
    SDK_REQUIRE(s.status() == CB_OK);
    const std::string out = cb::fs::to_text(stdfs::path(CB_SOURCE_DIR) / "no-such-folder");
    CB_CHECK_EQ(cb_file_translate(eng_testdata("no_such_file.py").c_str(), "cpp17", out.c_str(), nullptr, &t), CB_ERROR_NOT_FOUND);
    CB_CHECK(t == nullptr);
    CB_CHECK_EQ(cb_file_translate(eng_testdata("lz32.dll").c_str(), "cpp17", out.c_str(), nullptr, &t), CB_ERROR_UNSUPPORTED);
    CB_CHECK(eng_says("no front end"));
    cb_translate_options o = CB_TRANSLATE_OPTIONS_INIT;
    o.from = "klingon";
    CB_CHECK_EQ(cb_file_translate(eng_testdata("lz32.dll").c_str(), "cpp17", out.c_str(), &o, &t), CB_ERROR_INVALID_ARGUMENT);
    o.from = "python";
    CB_CHECK_EQ(cb_file_translate(eng_testdata("lz32.dll").c_str(), "klingon", out.c_str(), &o, &t), CB_ERROR_UNSUPPORTED);
    CB_CHECK(eng_says("cb_translate_path_list"));
    o.struct_size = 4;
    CB_CHECK_EQ(cb_file_translate(eng_testdata("lz32.dll").c_str(), "cpp17", out.c_str(), &o, &t), CB_ERROR_INVALID_ARGUMENT);
    CB_CHECK_EQ(cb_file_translate(nullptr, "cpp17", out.c_str(), nullptr, &t), CB_ERROR_INVALID_ARGUMENT);
    CB_CHECK(!stdfs::exists(cb::fs::from_text(out)));
    // a NULL translation reads as nothing
    CB_CHECK_EQ(cb_translation_verdict(nullptr), CB_TRANSLATION_REFUSED);
    CB_CHECK(std::string_view(cb_translation_detail(nullptr)).empty() && std::string_view(cb_translation_checked(nullptr)).empty());
    CB_CHECK(cb_translation_files(nullptr, &n) == nullptr && n == 0);
    cb_translation_free(nullptr);
});

CB_TEST("sdk.judge.errors", [] {
    cb_judge_info info{};
    CB_CHECK_EQ(cb_module_judge(nullptr, nullptr, &info), CB_ERROR_NOT_INITIALIZED);
    EngSession s;
    SDK_REQUIRE(s.status() == CB_OK);
    CB_CHECK_EQ(cb_module_judge(nullptr, nullptr, &info), CB_ERROR_INVALID_ARGUMENT);
    cb_verdict v{};
    CB_CHECK_EQ(cb_function_verdict(nullptr, nullptr, &v), CB_ERROR_INVALID_ARGUMENT);
    cb_binary* text = nullptr;
    SDK_REQUIRE(cb_binary_open(cb::fs::to_text(stdfs::path(CB_SOURCE_DIR).parent_path() / "sdk" / "CodeBreaker.Sdk" / "src" / "judge.cpp").c_str(), &text) == CB_OK);
    cb_judge_options o = CB_JUDGE_OPTIONS_INIT;
    o.struct_size = 2;
    CB_CHECK_EQ(cb_module_judge(text, &o, &info), CB_ERROR_INVALID_ARGUMENT);
    CB_CHECK(eng_says("CB_JUDGE_OPTIONS_INIT"));
    CB_CHECK_EQ(cb_module_judge(text, nullptr, &info), CB_ERROR_UNSUPPORTED);   // (a C file: nothing judges it)
    CB_CHECK(eng_says("no judge"));
    // a stop asked for before the call starts nothing
    cb_cancel* cancel = nullptr;
    SDK_REQUIRE(cb_cancel_create(&cancel) == CB_OK);
    cb_cancel_request(cancel);
    cb_work w = CB_WORK_INIT;
    w.cancel = cancel;
    o = CB_JUDGE_OPTIONS_INIT;
    o.work = &w;
    CB_CHECK_EQ(cb_module_judge(text, &o, &info), CB_ERROR_CANCELLED);
    cb_cancel_free(cancel);
    cb_binary_close(text);
});

// A small DLL made here, judged with our own compiler and assembler, and the linker in Core.dll. (Not with CB_OWN_FRONT=0.)
CB_TEST("sdk.judge.a_library_with_the_own_front_end", [] {
    if (!cb::toolchain::watcom::is_replaced()) throw cb::testing::Skipped("is about our own tools: not with CB_OWN_FRONT=0");
    if (!cb::build::own_tools::available()) throw cb::testing::Skipped("needs the build tools in the kernel");
    namespace own = cb::build::own_tools;
    const cb::fs::ScopedTempDir dir("sdkjudge");
    cb::fs::write_text(dir.path() / "flat.c", "int counted = 3;\nint twice(int n) { return n * 2; }\nint count(int by) { counted += by; return counted; }\n"
                                              "int __stdcall entry(void *module, unsigned reason, void *reserved) { return 1; }\n");
    CB_CHECK_EQ(own::run(own::Tool::Compiler, cb::build::Processor::i386, {"/c", "/O1", "/Zl", "flat.c"}, dir.path(), {}).exit_code, 0);
    CB_CHECK_EQ(own::run(own::Tool::Linker, cb::build::Processor::i386, {"/dll", "/entry:entry", "/export:twice", "/export:count", "/out:flat.dll", "flat.obj"}, dir.path(), {}).exit_code, 0);
    EngSession s;
    SDK_REQUIRE(s.status() == CB_OK);
    cb_binary* flat = nullptr;
    SDK_REQUIRE(cb_binary_open(cb::fs::to_text(dir.path() / "flat.dll").c_str(), &flat) == CB_OK);
    cb_judge_info info{};
    CB_CHECK_EQ(cb_module_judge(flat, nullptr, &info), CB_OK);
    CB_CHECK_EQ(info.functions, std::size_t{3});
    CB_CHECK_EQ(info.by_class[CB_VERDICT_NO_COMPILE], std::size_t{0});
    CB_CHECK_EQ(info.by_class[CB_VERDICT_VERIFIED] + info.by_class[CB_VERDICT_WEAK], std::size_t{3});
    cb_binary_close(flat);
});
