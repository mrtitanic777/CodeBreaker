// Tests of the 32-bit judge lane (win32), against recorded answers.
//
// The inputs: the fixed vectors and the confirm vectors, a member function's shaping, the names of imports a fingerprint compares, which
// are noise, and the bits of a return value that are leftovers -- each compared with the recorded value (testdata/win32/inputs.json,
// made by running the module's functions).
//
// The judge, on real modules: lz32.dll (19 flat-thunk stubs, imports of KERNEL32) and the Windows 95 version.dll (a flat thunk too, a larger
// one). Each was decompiled and rebuilt with OpenWatcom (the rebuilt DLL is testdata/win32/<module>/rebuilt.dll) and judged every
// function it built, 20 and 32 of them; this runs the C++ judge on the same original and the same rebuilt DLL and compares verdict, reason,
// limits (coverage, paths=N / paths-all, argc-unknown) and the line saying what differed, function by function. What the lane asks of its
// environment -- how many arguments each import takes, the headers' declaration of each import it stubbed, which functions are the thunk
// compiler's stubs -- is recorded beside it (verdicts.json) and given here as answers: the lane's own work is what is compared. The fingerprint
// cache is off on both sides.
//
// They need the symbolic lifter (decompile/engine: pcodecheck.exe and its languages) and the emulator's libraries (unicorn, cbtrace);
// without the lifter they say so and pass.
//
// Design notes:
//   * the cache key of an original's fingerprint is made from text;
//   * the profile's digest is made from this lane's own settings text (the revision, the comparer's, the inputs, the flags, the compiler's
//     stamp);
//   * a trace that fails is a fingerprint with `err` naming the error's kind; a missing module goes on;
//   * the thunk stubs of a module come from Services (the symbol tables' recognition of the thunk compiler's functions), not from a module-level
//     table keyed by path.
#include "verify/lanes/win32.hpp"

#include <algorithm>
#include <iostream>
#include <nlohmann/json.hpp>
#include <set>
#include <span>

#include "core/crypto.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "core/unicorn_api.hpp"
#include "formats/pe.hpp"
#include "jobs/workers.hpp"
#include "platforms/decoder.hpp"
#include "core/text.hpp"
#include "emulate/pcode.hpp"
#include "formats/pe_functions.hpp"
#include "symbols/prototypes.hpp"
#include "verify/lanes/win32_internal.hpp"

namespace {

using cb::Json;
using cb::verify::lanes::Win32Lane;
using Vector = Win32Lane::Vector;
namespace stdfs = std::filesystem;

stdfs::path data(const std::string& relative) { return cb::testing::data_path("verify/lanes/testdata/win32/" + relative); }

// ---- the inputs ------------------------------------------------------------------------------------------------------------------

void check_vector(const Vector& v, const Json& want) {
    std::vector<std::int64_t> args = want["args"].get<std::vector<std::int64_t>>();
    CB_CHECK(v.args == args);
    CB_CHECK_EQ(v.stub_ret.value_or(0), want["stub_ret"].get<std::int64_t>());
    CB_CHECK_EQ(v.mem_init ? v.mem_init->size() : std::size_t(0), want["mem"].size());
    if (!v.mem_init || v.mem_init->size() != want["mem"].size()) return;
    for (std::size_t i = 0; i < want["mem"].size(); ++i) {
        const Json& m = want["mem"][i];
        const cb::verify::guided::MemInit& got = (*v.mem_init)[i];
        CB_CHECK_EQ(got.address, m[0].get<std::uint64_t>());
        CB_CHECK_EQ(got.data.size(), m[1].get<std::size_t>());
        CB_CHECK_EQ(cb::crypto::to_hex(cb::crypto::sha1(got.data)), m[2].get<std::string>());
    }
}

Json inputs() { return cb::json::load(data("inputs.json")); }

}  // namespace

CB_TEST("verify.win32.result_of_a_declaration", [] {
    using R = Win32Lane::Result;
    CB_CHECK(Win32Lane::result_of("uint4 __stdcall f(uint4 a);") == R::Word);
    CB_CHECK(Win32Lane::result_of("uint8 f(void);") == R::Pair);
    CB_CHECK(Win32Lane::result_of("unsigned long long __cdecl f(int a);") == R::Pair);
    CB_CHECK(Win32Lane::result_of("undefined8 f(void);") == R::Pair);
    CB_CHECK(Win32Lane::result_of("float10 f(void);") == R::Float);
    CB_CHECK(Win32Lane::result_of("long double f(void);") == R::Float);
    CB_CHECK(Win32Lane::result_of("double __stdcall f(double x);") == R::Float);
    CB_CHECK(Win32Lane::result_of("uint8 *f(void);") == R::Word);   // a pointer to a 64-bit value is a pointer
    CB_CHECK(Win32Lane::result_of("void f(uint8 a);") == R::Word);  // (a parameter's type is not the result's)
    CB_CHECK(Win32Lane::result_of("not a declaration") == R::Word);
    // a function gives nothing where its C has a `return;` and no value anywhere
    CB_CHECK(Win32Lane::gives_nothing("int f(void)\n\n{\n  returned = 1;\n  if (x) {\n    return;\n  }\n  g();\n  return;\n}"));
    CB_CHECK(!Win32Lane::gives_nothing("int f(void) { if (x) return; return 1; }"));
    CB_CHECK(!Win32Lane::gives_nothing("int f(void) { for (;;) g(); }"));
});

CB_TEST("verify.win32.fixed_vectors", [] {
    const Json want = inputs();
    const std::vector<Vector> got = Win32Lane::vectors();
    CB_CHECK_EQ(got.size(), want["vectors"].size());
    for (std::size_t i = 0; i < got.size() && i < want["vectors"].size(); ++i) check_vector(got[i], want["vectors"][i]);
});

CB_TEST("verify.win32.confirm_vectors", [] {
    const Json want = inputs();
    const std::vector<Vector> got = Win32Lane::confirm_vectors();
    CB_CHECK_EQ(got.size(), want["confirm"].size());
    for (std::size_t i = 0; i < got.size() && i < want["confirm"].size(); ++i) check_vector(got[i], want["confirm"][i]);
});

CB_TEST("verify.win32.member_function_shapes", [] {
    const Json want = inputs();
    Vector v;
    v.args = {11, 22, 33, 44};
    const Vector a = Win32Lane::in_ecx(v);
    const Json& one = want["in_ecx_full"];
    CB_CHECK_EQ(std::int64_t(*a.ecx), one["ecx"].get<std::int64_t>());
    CB_CHECK(a.args == one["args"].get<std::vector<std::int64_t>>());
    CB_CHECK(a.given && *a.given == one["given"].get<std::vector<std::int64_t>>());
    CB_CHECK(!a.edx);
    const Vector b = Win32Lane::in_ecx_edx(v);
    const Json& two = want["in_ecx_edx_full"];
    CB_CHECK_EQ(std::int64_t(*b.ecx), two["ecx"].get<std::int64_t>());
    CB_CHECK_EQ(std::int64_t(*b.edx), two["edx"].get<std::int64_t>());
    CB_CHECK(b.args == two["args"].get<std::vector<std::int64_t>>());
    CB_CHECK(b.given && *b.given == two["given"].get<std::vector<std::int64_t>>());
    // shaping twice is shaping once: a directed input is shaped when it is made and again when it is run
    CB_CHECK(Win32Lane::in_ecx(a).args == a.args);
    CB_CHECK(Win32Lane::in_ecx_edx(b).args == b.args);
});

CB_TEST("verify.win32.a_landing_pad_is_a_number_of_its_own_and_an_object_has_something_before_it", [] {
    const auto pads = Win32Lane::landing_pads();
    CB_CHECK_EQ(pads.address, std::uint64_t(Win32Lane::kSafe));
    auto word = [](const auto& m, std::uint64_t at) {
        const std::size_t i = at - m.address;
        return std::uint32_t(m.data[i]) | std::uint32_t(m.data[i + 1]) << 8 | std::uint32_t(m.data[i + 2]) << 16 | std::uint32_t(m.data[i + 3]) << 24;
    };
    CB_CHECK_EQ(word(pads, Win32Lane::kSafe), Win32Lane::kSafe);
    CB_CHECK_EQ(word(pads, Win32Lane::kSafe + 0x14), Win32Lane::kSafe + 0x14);   // (a method table read out of it leads to a pad again)
    bool before = false;
    for (const Vector& v : Win32Lane::vectors())
        for (const auto& m : v.mem_init.value_or(std::vector<cb::verify::guided::MemInit>{}))
            if (m.address < Win32Lane::kObject && m.address + m.data.size() > Win32Lane::kObject) {
                before = true;
                CB_CHECK_EQ(word(m, Win32Lane::kObject), Win32Lane::kSafe);
                const std::uint32_t stepped_back = word(m, Win32Lane::kObject - 0x10);
                CB_CHECK(stepped_back >= Win32Lane::kSafe && stepped_back < Win32Lane::kSafe + 0x1000);
            }
    CB_CHECK(before);
});

CB_TEST("verify.win32.the_pads_a_run_called", [] {
    cb::verify::compare::Fingerprint f;
    f.deps = {"CALLBACK.3(a0,S,1)", "KERNEL32.CLOSEHANDLE(1)", "CALLBACK.740()", "CALLBACK.3(7)", "CALLBACK.3C(1,2)", "GATE.GATE_BFF8641C(1)"};
    const std::vector<std::pair<std::string, std::int64_t>> want = {{"CALLBACK.3", 3}, {"CALLBACK.740", 0}, {"CALLBACK.3", 1}, {"CALLBACK.3", -3}, {"GATE.GATE_BFF8641C", 1}};
    CB_CHECK(cb::verify::lanes::win32::pads_called(f) == want);
});

CB_TEST("verify.win32.a_rebuilt_functions_address_is_the_originals", [] {
    cb::emulate::Run run;
    run.results["EAX"] = cb::emulate::Register(std::uint64_t{0x6E001000});
    run.writes = {{0x500000, 4, 0x6E001020, std::nullopt, false}, {0x500004, 4, 0x6E001021, std::nullopt, false}, {0x500008, 2, 0x1020, std::nullopt, false}};
    cb::emulate::Call call;
    call.name = "USER32!SetWindowLongA";
    call.args = std::vector<std::int64_t>{7, -4, 0x6E001020};
    run.calls = {call, cb::emulate::Call{}};
    cb::verify::lanes::win32::name_functions_as_the_original(run, {{0x6E001000, 0x7C7A1000}, {0x6E001020, 0x7C7A40F7}});
    CB_CHECK_EQ(std::get<std::uint64_t>(*run.results.find("EAX")), std::uint64_t(0x7C7A1000));
    CB_CHECK_EQ(run.writes[0].value, std::uint64_t(0x7C7A40F7));
    CB_CHECK_EQ(run.writes[1].value, std::uint64_t(0x6E001021));   // (inside a function: no function's address)
    CB_CHECK_EQ(run.writes[2].value, std::uint64_t(0x1020));
    CB_CHECK(*run.calls[0].args == (std::vector<std::int64_t>{7, -4, 0x7C7A40F7}));
});

CB_TEST("verify.win32.imports_that_give_out_memory", [] {
    CB_CHECK(Win32Lane::gives_memory("GlobalAlloc") && Win32Lane::gives_memory("HEAPALLOC") && Win32Lane::gives_memory("malloc"));
    CB_CHECK_EQ(Win32Lane::fills("GetClientRect", 1).dwords, std::int64_t(4));
    CB_CHECK_EQ(Win32Lane::fills("USER32.GETWINDOWRECT", 1).dwords, std::int64_t(4));
    CB_CHECK(Win32Lane::fills("GetClientRect", 0).dwords == 0 && Win32Lane::fills("CloseHandle", 0).dwords == 0);
    CB_CHECK_EQ(Win32Lane::fills("USER32.UNIONRECT", 0).dwords, std::int64_t(4));
    CB_CHECK(Win32Lane::fills("USER32.UNIONRECT", 1).dwords == 0 && Win32Lane::fills("IntersectRect", 0).dwords == 4);
    CB_CHECK(Win32Lane::fills("SetRectEmpty", 0).dwords == 4 && Win32Lane::fills("SetRectEmpty", 0).values.size() == 4 && Win32Lane::fills("SetRectEmpty", 0).values.front() == 0);
    CB_CHECK_EQ(Win32Lane::fills("KERNEL32.GETSTARTUPINFOA", 0).dwords, std::int64_t(17));
    CB_CHECK_EQ(Win32Lane::fills("GetStartupInfoA", 0).values.front(), std::uint32_t(68));
    CB_CHECK(!Win32Lane::gives_memory("GlobalFree") && !Win32Lane::gives_memory("CreateFileA") && !Win32Lane::gives_memory(""));
    Vector v = Win32Lane::vectors().front();
    v.memory = true;
    CB_CHECK(Win32Lane::from_guided(Win32Lane::to_guided(v)).memory);
    CB_CHECK(!Win32Lane::from_guided(Win32Lane::to_guided(Win32Lane::vectors().front())).memory);
});

CB_TEST("verify.win32.each_call_a_run_answers_has_an_answer_of_its_own", [] {
    using cb::verify::concolic::InputVar;
    using cb::emulate::native_trace::GivenBack;
    Vector v;
    v.args = {1, 2};
    v.stub_ret = 9;
    v.given_back.emplace();
    const std::int64_t place = GivenBack::place_of(1, 2);
    cb::verify::concolic::Vars names;
    names["ret1"] = {InputVar::Place::Ret, 2, 32, 9};
    names["given"] = {InputVar::Place::Ret, place, 32, Win32Lane::kSafe};
    CB_CHECK(!Win32Lane::derive(v, {{"ret1", 9}, {"given", Win32Lane::kSafe}}, names, {}));
    CB_CHECK(!Win32Lane::derive(v, {{"ret1", Win32Lane::kStackLow + 0x100}}, names, {}));   // the address of a local is no answer
    const auto w = Win32Lane::derive(v, {{"ret1", 5}, {"given", 3}}, names, {});
    CB_CHECK(w.has_value());
    if (!w) return;
    CB_CHECK(w->answers == (std::vector<std::int64_t>{9, 5}));   // (the first call answers what it did)
    CB_CHECK_EQ(w->stub_ret.value_or(0), std::int64_t(9));
    CB_CHECK(w->given_back && w->given_back->at(place) == 3u);
    const Vector back = Win32Lane::from_guided(Win32Lane::to_guided(*w));
    CB_CHECK(back.answers == w->answers && back.given_back == w->given_back);
});

CB_TEST("verify.win32.import_names", [] {
    const Json want = inputs();
    for (const Json& pair : want["norm"]) CB_CHECK_EQ(Win32Lane::normalise_import(pair[0].get<std::string>()), pair[1].get<std::string>());
    for (const Json& pair : want["noise"]) CB_CHECK_EQ(Win32Lane::is_noise(pair[0].get<std::string>()), pair[1].get<bool>());
});

CB_TEST("verify.win32.return_value_leftovers", [] {
    using cb::verify::compare::Fingerprint;
    for (const Json& c : inputs()["leftovers"]) {
        std::size_t asked = 0;
        std::vector<std::uint32_t> sentinels;
        const auto make = [](std::int64_t ret, const std::string& exit, const std::vector<std::string>& deps) {
            Fingerprint f;
            f.ret = ret;
            f.exit = exit;
            f.deps = deps;
            return f;
        };
        const Fingerprint a = make(c["a_ret"].get<std::int64_t>(), c["a_exit"].get<std::string>(), c["a_deps"].get<std::vector<std::string>>());
        const Win32Lane::RunOriginal retail = [&](const Vector& v) {
            if (v.eax != 0) return a;   // (what EAX held changes nothing)
            ++asked;
            if (v.sentinels) sentinels.assign(v.sentinels->begin(), v.sentinels->end());
            return make(c["c_ret"].get<std::int64_t>(), c["c_exit"].get<std::string>(), c["c_deps"].get<std::vector<std::string>>());
        };
        Vector v;
        v.args = {1};
        CB_CHECK_EQ(std::int64_t(Win32Lane::undefined_ret_bits(retail, v, a)), c["bits"].get<std::int64_t>());
        CB_CHECK_EQ(asked, c["asked"].get<std::size_t>());
        if (asked != 0) {
            // the saved registers hold the opposite bits of what they hold at entry
            const std::vector<std::int64_t> want = c["sentinels"].get<std::vector<std::int64_t>>();
            CB_CHECK_EQ(sentinels.size(), want.size());
            for (std::size_t i = 0; i < sentinels.size() && i < want.size(); ++i) CB_CHECK_EQ(std::int64_t(sentinels[i]), want[i]);
        }
    }
});

CB_TEST("verify.win32.guided_round_trip", [] {
    for (Vector v : Win32Lane::confirm_vectors()) {
        v.ecx = 0x1234;
        v.edx = 0x5678;
        v.given = std::vector<std::int64_t>{1, 2, 3, 4};
        v.room = 99;
        v.sentinels = std::array<std::uint32_t, 4>{1, 2, 3, 4};
        const Vector back = Win32Lane::from_guided(Win32Lane::to_guided(v));
        CB_CHECK(back.args == v.args);
        CB_CHECK(back.stub_ret == v.stub_ret);
        CB_CHECK(back.mem_init == v.mem_init);
        CB_CHECK(back.ecx == v.ecx && back.edx == v.edx);
        CB_CHECK(back.given == v.given);
        CB_CHECK(back.room == v.room);
        CB_CHECK(back.sentinels == v.sentinels);
    }
});

// What a symbolic exploration sets: an argument, ECX, what the imports return, bytes of memory (runs of neighbours made one).
CB_TEST("verify.win32.derive", [] {
    using cb::verify::concolic::InputVar;
    Vector v;
    v.args = {10, 20, 30, 40};
    v.ecx = 7;
    v.given = std::vector<std::int64_t>{7, 10, 20, 30, 40};
    cb::verify::concolic::Vars names;
    names["a1"] = {InputVar::Place::Arg, 1, 32, 20};
    names["rc"] = {InputVar::Place::Reg, 1, 32, 7};
    names["r0"] = {InputVar::Place::Ret, 0, 32, 0};
    names["m0"] = {InputVar::Place::Mem, 0x206000, 8, 0};
    names["m1"] = {InputVar::Place::Mem, 0x206001, 8, 0};
    names["m2"] = {InputVar::Place::Mem, 0x206010, 8, 0};
    names["late"] = {InputVar::Place::Arg, 9, 32, 0};   // an argument the function does not have: ignored
    // nothing differs from what the input already is
    CB_CHECK(!Win32Lane::derive(v, {{"a1", 20}, {"rc", 7}, {"m0", 0}}, names, {}));
    const auto w = Win32Lane::derive(v, {{"a1", 0x1'0000'0005ull}, {"rc", 8}, {"r0", 1}, {"m0", 0xAB}, {"m1", 0xCD}, {"m2", 0xEF}, {"late", 5}}, names, {});
    CB_CHECK(w.has_value());
    if (!w) return;
    CB_CHECK_EQ(w->args[1], std::int64_t(5));      // masked to 32 bits
    CB_CHECK_EQ(std::int64_t(*w->ecx), std::int64_t(8));
    CB_CHECK_EQ(w->stub_ret.value_or(0), std::int64_t(1));
    CB_CHECK(w->mem_init.has_value());
    if (w->mem_init) {
        CB_CHECK_EQ(w->mem_init->size(), std::size_t(2));   // 206000-206001 as one run, 206010 as another
        CB_CHECK_EQ((*w->mem_init)[0].address, std::uint64_t(0x206000));
        CB_CHECK((*w->mem_init)[0].data == (cb::Bytes{0xAB, 0xCD}));
        CB_CHECK_EQ((*w->mem_init)[1].address, std::uint64_t(0x206010));
    }
    CB_CHECK(w->given && (*w->given)[0] == 8 && (*w->given)[2] == 5);   // what the calls' arguments are named by follows
    // the inputs are the shaped ones: a derived input of a member function keeps its ECX
    Vector plain;
    plain.args = {1, 2, 3, 4};
    const auto shaped = Win32Lane::derive(plain, {{"a1", 9}}, names, Win32Lane::in_ecx);
    CB_CHECK(shaped.has_value() && shaped->ecx.has_value());
});

// ---- the judge on real modules ---------------------------------------------------------------------------------------------------

namespace {

namespace emu = cb::emulate::emulator;

std::string word_of(cb::store::Verdict v) { return std::string(cb::store::word(v)); }

// One module: every function recorded as judged, judged again here.
void check_module(const std::string& folder, const stdfs::path& original) {
    const stdfs::path decompiler_bin = cb::fs::executable_path().parent_path();   // (pcodecheck.exe is built beside the tests)
    const stdfs::path languages = cb::testing::data_path("decompile/engine/languages");
    cb::emulate::pcode::LifterSet lifters(cb::emulate::pcode::PcodeConfig::from_environment(decompiler_bin, languages));
    if (lifters.get(cb::emulate::pcode::Mode::X86Flat32) == nullptr) {
        throw cb::testing::Skipped("win32 tests: no x86 lifter (" + decompiler_bin.string() + ")");
    }
    const Json golden = cb::json::load(data(folder + "/verdicts.json"));
    const Json& env = golden["environment"];
    std::map<std::string, std::optional<std::int64_t>> argc;
    for (const auto& [key, value] : env["argc"].items()) argc[key] = value.is_null() ? std::nullopt : std::optional<std::int64_t>(value.get<std::int64_t>());
    std::map<std::string, cb::symbols::prototypes::Prototype> prototypes;
    for (const auto& [name, params] : env["prototypes"].items()) {
        cb::symbols::prototypes::Prototype p;
        for (const Json& param : params) p.parameters.push_back({param[0].get<std::string>(), param[1].get<std::string>()});
        prototypes[name] = std::move(p);
    }

    Win32Lane::Services services{.lifters = &lifters};
    services.tracer.resolve = [](std::string_view name) { return stdfs::path(std::string(name)); };
    services.tracer.prototype = [&prototypes](std::string_view name) -> std::optional<cb::symbols::prototypes::Prototype> {
        const auto it = prototypes.find(std::string(name));
        return it != prototypes.end() ? std::optional(it->second) : std::nullopt;
    };
    services.import_argc = [&argc](std::string_view dll, std::string_view name) -> std::optional<std::int64_t> {
        const auto it = argc.find(std::string(dll) + "|" + std::string(name));
        return it != argc.end() ? it->second : std::nullopt;
    };

    cb::verify::lanes::Win32Lane::Context context(services, original);
    for (const auto& [hex, name] : golden["stubs"].items()) context.stubs.at[std::stoull(hex, nullptr, 16)] = name.get<std::string>();
    for (const auto& [name, n] : golden["stub_argc"].items()) context.stubs.argc[name] = n.is_null() ? std::nullopt : std::optional<std::int64_t>(n.get<std::int64_t>());

    std::size_t judged = 0, matched = 0;
    for (const auto& [name, want] : golden["items"].items()) {
        Win32Lane::Item item;
        item.key = want["key"].get<std::string>();
        item.va = want["va"].get<std::uint32_t>();
        item.dll = data(folder + "/rebuilt.dll");
        item.entry = want["entry"].get<std::uint64_t>();
        item.regs = want["regs"].get<int>();
        const cb::store::Judgement got = Win32Lane::judge_function(context, item);
        ++judged;
        const std::vector<std::string> want_limits = want["limits"].get<std::vector<std::string>>();
        const bool same = word_of(got.verdict) == want["verdict"].get<std::string>() && got.reason == want["reason"].get<std::string>() &&
                          got.limits == want_limits && got.detail == want["detail"].get<std::string>();
        if (same) ++matched;
        else {
            std::string limits;
            for (const std::string& l : got.limits) limits += l + ",";
            cb::testing::count_check();
            cb::testing::record_failure(__FILE__, __LINE__,
                                        std::format("{}.{}: got {} '{}' [{}] '{}'\n    want {} '{}' [{}] '{}'", folder, name, word_of(got.verdict), got.reason, limits,
                                                    got.detail, want["verdict"].get<std::string>(), want["reason"].get<std::string>(),
                                                    cb::text::join(want_limits, ","), want["detail"].get<std::string>()));
        }
    }
    CB_CHECK_EQ(judged, golden["items"].size());
    CB_CHECK_EQ(matched, judged);
}

}  // namespace


CB_TEST("verify.win32.judge_lz32", [] { check_module("lz32", cb::testing::data_path("formats/testdata/lz32.dll")); });
CB_TEST("verify.win32.judge_version", [] { check_module("version", cb::testing::data_path("build/testdata/flat_thunk/version.dll")); });

// The module's functions are the carve's starts, ascending (what the lane prepares, and what every verdict's key is made from).
CB_TEST("verify.win32.functions_of_a_module", [] {
    const Json want = inputs()["functions"];
    const std::vector<std::uint32_t> lz32 = Win32Lane::functions(cb::testing::data_path("formats/testdata/lz32.dll"));
    const std::vector<std::uint32_t> version = Win32Lane::functions(cb::testing::data_path("build/testdata/flat_thunk/version.dll"));
    CB_CHECK(std::vector<std::uint64_t>(lz32.begin(), lz32.end()) == want["lz32"].get<std::vector<std::uint64_t>>());
    CB_CHECK(std::vector<std::uint64_t>(version.begin(), version.end()) == want["version"].get<std::vector<std::uint64_t>>());
    CB_CHECK_THROWS_AS(cb::FormatError, (void)Win32Lane::functions(data("inputs.json")));   // not a PE image
});

// A run asks for the argument count of each import it meets, thousands of times a module: the knowledge behind it is asked once per import (a
// judge of version.dll took 3 s instead of 10 s for it).
CB_TEST("verify.win32.an_imports_argument_count_is_asked_once", [] {
    Win32Lane::Services services{.lifters = nullptr};
    int asked = 0;
    services.import_argc = [&asked](std::string_view dll, std::string_view name) -> std::optional<std::int64_t> {
        ++asked;
        if (name == "CloseHandle") return 1;
        (void)dll;
        return std::nullopt;   // (an unknown count is an answer too)
    };
    const Win32Lane::Context context(services, "lz32.dll");
    for (int i = 0; i < 5; ++i) {
        CB_CHECK(context.import_argc("KERNEL32", "CloseHandle") == std::optional<std::int64_t>(1));
        CB_CHECK(!context.import_argc("KERNEL32", "NoSuchCall").has_value());
    }
    CB_CHECK_EQ(asked, 2);
    CB_CHECK(!context.import_argc("USER32", "CloseHandle").has_value() || asked == 3);   // (the module is part of the question)
});

// GDI32's BFF493B2 asks which of its own functions it was given: in a rebuild that one is somewhere else.
CB_TEST("verify.win32.an_input_that_is_a_function_is_the_rebuilds_own_in_its_run", [] {
    Vector v;
    v.args = {0x206080, 0xBFF4930E, 7};
    v.ecx = 0xBFF4930E;
    v.edx = 0xBFF4930F;   // (inside it)
    v.mem_init = std::vector<cb::verify::guided::MemInit>{{0x206000, {0x0E, 0x93, 0xF4, 0xBF}}, {0x206010, {0x0E, 0x93, 0xF4, 0xBF, 0}}};
    const Vector given = cb::verify::lanes::win32::with_functions_of_the_rebuild(v, {{0xBFF4930E, 0x10001234}});
    CB_CHECK(given.args == (std::vector<std::int64_t>{0x206080, 0x10001234, 7}));
    CB_CHECK(given.ecx == 0x10001234u && given.edx == 0xBFF4930Fu);
    CB_CHECK(given.mem_init->at(0).data == (cb::Bytes{0x34, 0x12, 0x00, 0x10}));
    CB_CHECK(given.mem_init->at(1).data == v.mem_init->at(1).data);
    CB_CHECK(cb::verify::lanes::win32::with_functions_of_the_rebuild(v, {}).args == v.args);
    CB_CHECK(cb::verify::lanes::win32::holds_a_function(v, {{0xBFF4930E, 0x10001234}}));
    CB_CHECK(!cb::verify::lanes::win32::holds_a_function(v, {{0xBFF49310, 0x10001234}}));
});

// ... and where it is a number to the function, it is that number in both (COMCTL32's BFEFBB6D multiplies it).
CB_TEST("verify.win32.an_input_that_is_a_function_by_chance_stays_the_number", [] {
    using cb::formats::pe::Image;
    cb::emulate::pcode::LifterSet lifters(cb::emulate::pcode::PcodeConfig::from_environment(cb::fs::executable_path().parent_path(), cb::testing::data_path("decompile/engine/languages")));
    if (lifters.get(cb::emulate::pcode::Mode::X86Flat32) == nullptr) throw cb::testing::Skipped("no x86 lifter");
    const cb::fs::ScopedTempDir dir("cb_win32_functions");
    const std::filesystem::path module = cb::testing::data_path("formats/testdata/lz32.dll");
    const Image image = Image::open(module);
    const std::vector<std::uint32_t> functions = Win32Lane::functions(module);
    std::uint32_t at = 0;
    for (std::size_t i = 0; i + 1 < functions.size() && at == 0; ++i)
        if (functions[i + 1] - functions[i] >= 0x20) at = functions[i];
    CB_CHECK(at != 0);
    if (at == 0) return;
    const std::uint32_t given = functions.back(), its_own = given + 0x10;   // one of the original's functions, and where the rebuild has it
    const auto with = [&](const char* name, cb::Bytes body, std::uint32_t function, const cb::Bytes& after) {
        for (int k = 0; k < 4; ++k) body.push_back(static_cast<std::uint8_t>(function >> (8 * k)));
        body.insert(body.end(), after.begin(), after.end());
        cb::Bytes bytes(image.data().begin(), image.data().end());
        const auto rva = static_cast<std::uint32_t>(at - image.header().image_base);
        for (const cb::formats::pe::Section& s : image.sections())
            if (rva >= s.virtual_address && rva < s.virtual_address + s.raw_size) std::ranges::copy(body, bytes.begin() + (s.raw_ptr + (rva - s.virtual_address)));
        cb::fs::write_file(dir.path() / name, bytes);
        return dir.path() / name;
    };
    Win32Lane::Services services{.lifters = &lifters};
    services.tracer.resolve = [](std::string_view name) { return std::filesystem::path(std::string(name)); };
    const auto judged = [&](const std::filesystem::path& original, const std::filesystem::path& rebuilt) {
        Win32Lane::Context context(services, original);
        context.original_of[its_own] = given;
        context.rebuilt_of[given] = its_own;
        Win32Lane::Item item;
        item.key = std::format("{:x}", at), item.va = at, item.dll = rebuilt, item.entry = at;
        return Win32Lane::judge_function(context, item).verdict;
    };
    const cb::Bytes asks = {0x33, 0xC0, 0x81, 0x7C, 0x24, 0x04}, answers = {0x0F, 0x94, 0xC0, 0xC3};              // xor eax, eax; cmp dword [esp+4], function; sete al; ret
    const auto which = with("which.dll", asks, given, answers);
    CB_CHECK(judged(which, with("own.dll", asks, its_own, answers)) == cb::store::Verdict::Equivalent);
    CB_CHECK(judged(which, with("other.dll", asks, its_own + 4, answers)) == cb::store::Verdict::Divergent);
    const cb::Bytes takes = {0x8B, 0x44, 0x24, 0x04, 0x3D}, triples = {0x74, 0x01, 0x90, 0x6B, 0xC0, 0x03, 0xC3};   // mov eax, [esp+4]; cmp eax, function; je over; nop; over: imul eax, eax, 3; ret
    CB_CHECK(judged(with("number.dll", takes, given, triples), with("number2.dll", takes, its_own, triples)) == cb::store::Verdict::Equivalent);
});

// The harness's stack is all zeros: what reads a variable nothing gave a value gives back the same as `xor eax, eax` on it, and must not count as the same.
CB_TEST("verify.win32.c_that_reads_what_nothing_gave_is_not_the_same", [] {
    using cb::formats::pe::Image;
    cb::emulate::pcode::LifterSet lifters(cb::emulate::pcode::PcodeConfig::from_environment(cb::fs::executable_path().parent_path(), cb::testing::data_path("decompile/engine/languages")));
    if (lifters.get(cb::emulate::pcode::Mode::X86Flat32) == nullptr) throw cb::testing::Skipped("no x86 lifter");
    const cb::fs::ScopedTempDir dir("cb_win32_leftovers");
    const std::filesystem::path module = cb::testing::data_path("formats/testdata/lz32.dll");
    const std::vector<std::uint32_t> functions = Win32Lane::functions(module);
    std::uint32_t at = 0;
    for (std::size_t i = 0; i + 1 < functions.size() && at == 0; ++i)
        if (functions[i + 1] - functions[i] >= 0x20) at = functions[i];
    CB_CHECK(at != 0);
    if (at == 0) return;
    const auto with = [&](const char* name, const cb::Bytes& code) {
        const Image image = Image::open(module);
        cb::Bytes bytes(image.data().begin(), image.data().end());
        const auto rva = static_cast<std::uint32_t>(at - image.header().image_base);
        for (const cb::formats::pe::Section& s : image.sections())
            if (rva >= s.virtual_address && rva < s.virtual_address + s.raw_size) std::ranges::copy(code, bytes.begin() + (s.raw_ptr + (rva - s.virtual_address)));
        cb::fs::write_file(dir.path() / name, bytes);
        return dir.path() / name;
    };
    const std::filesystem::path original = with("original.dll", {0x31, 0xC0, 0xC3});   // xor eax, eax; ret
    Win32Lane::Services services{.lifters = &lifters};
    services.tracer.resolve = [](std::string_view name) { return stdfs::path(std::string(name)); };
    const Win32Lane::Context context(services, original);
    const auto judged = [&](const std::filesystem::path& rebuilt, Win32Lane::Result result = Win32Lane::Result::Word) {
        Win32Lane::Item item;
        item.result = result;
        item.key = std::format("{:x}", at), item.va = at, item.dll = rebuilt, item.entry = at;
        return Win32Lane::judge_function(context, item);
    };
    const cb::store::Judgement same = judged(with("same.dll", {0x33, 0xC0, 0xC3}));
    CB_CHECK_EQ(same.reason, std::string());
    CB_CHECK(same.verdict == cb::store::Verdict::Equivalent || same.verdict == cb::store::Verdict::Consistent);
    const cb::store::Judgement reads = judged(with("reads.dll", {0x8B, 0x44, 0x24, 0xE0, 0xC3}));   // mov eax, [esp-20h]; ret
    CB_CHECK(reads.verdict == cb::store::Verdict::Divergent);
    CB_CHECK_EQ(reads.reason, std::string("reads-what-nothing-gave"));
    // C that gives nothing back where the original gives 0: a limit of the verdict, and wrong where a caller reads it
    const cb::store::Judgement nothing = judged(with("other.dll", {0xB8, 0x07, 0x00, 0x00, 0x00, 0xC3}), Win32Lane::Result::Nothing);   // mov eax, 7; ret
    CB_CHECK(nothing.verdict == cb::store::Verdict::Equivalent || nothing.verdict == cb::store::Verdict::Consistent);
    CB_CHECK(std::ranges::find(nothing.limits, std::string(Win32Lane::kLeaves)) != nothing.limits.end());
    const cb::store::Judgement lost = judged(with("same.dll", {0x33, 0xC0, 0xC3}), Win32Lane::Result::Lost);
    CB_CHECK(lost.verdict == cb::store::Verdict::Divergent);
    CB_CHECK_EQ(lost.reason, std::string("result-lost"));
    // EAX as it was at the call, for a caller that goes on with it: no C gives that back (KERNEL32's BFF7426D)
    const Win32Lane::Context keeps(services, with("keeps.dll", {0x50, 0x31, 0xC0, 0x58, 0xC3}));   // push eax; xor eax, eax; pop eax; ret
    for (const Win32Lane::Result result : {Win32Lane::Result::Lost, Win32Lane::Result::Nothing}) {
        Win32Lane::Item item;
        item.result = result;
        item.key = std::format("{:x}", at), item.va = at, item.dll = dir.path() / "same.dll", item.entry = at;
        CB_CHECK_EQ(Win32Lane::judge_function(keeps, item).reason, std::string(result == Win32Lane::Result::Lost ? "result-lost" : ""));
    }
});

// A call that is sent to the original's function gets there with nothing of the caller's in EAX (KERNEL32's bff7426d gives back the EAX it was called with).
CB_TEST("verify.win32.what_is_called_in_place_of_a_wrong_function_finds_nothing_in_eax", [] {
    using cb::formats::pe::Image;
    const cb::fs::ScopedTempDir dir("cb_win32_originals");
    const std::filesystem::path original = cb::testing::data_path("formats/testdata/lz32.dll"), rebuilt = dir.path() / "m.dll";
    std::filesystem::copy_file(original, rebuilt);
    // the first call from one function of it to another
    const std::vector<std::uint32_t> functions = Win32Lane::functions(original);
    const Image image = Image::open(original);
    const auto word = [](std::span<const std::uint8_t> b, std::size_t at) { return std::uint32_t(b[at]) | std::uint32_t(b[at + 1]) << 8 | std::uint32_t(b[at + 2]) << 16 | std::uint32_t(b[at + 3]) << 24; };
    std::size_t site = 0;
    std::uint32_t called = 0, after = 0;
    for (const cb::formats::pe::Section& s : image.sections()) {
        if (!s.is_code()) continue;
        for (std::size_t i = 0; i + 5 <= s.raw_size && called == 0; ++i) {
            const auto next = static_cast<std::uint32_t>(image.header().image_base + s.virtual_address + i + 5);
            const std::uint32_t target = next + word(image.data(), s.raw_ptr + i + 1);
            const auto in = std::ranges::upper_bound(functions, next - 5);
            if (image.data()[s.raw_ptr + i] == 0xE8 && std::ranges::binary_search(functions, target) && in != functions.begin() && *std::prev(in) != target)
                site = s.raw_ptr + i, called = target, after = next;
        }
    }
    CB_CHECK(called != 0);
    if (called == 0) return;
    cb::jobs::TokenWriter handed;
    handed.integer(0).integer(0).integer(static_cast<std::int64_t>(functions.size()));
    for (const std::uint32_t f : functions)
        handed.text(std::format("f_{:x}", f)).text(std::format("{:x}", f)).integer(f == called ? 0x12345678 : f).text(cb::fs::to_text(rebuilt)).integer(f).integer(f == called ? 1 : 0).integer(f == called ? Win32Lane::kInEcx : 0).integer(0);
    cb::verify::lanes::Built made;
    made.handed = handed.str();
    const Win32Lane lane(Win32Lane::Services{.lifters = nullptr});
    CB_CHECK(lane.with_originals(made, {std::format("f_{:x}", called)}, original).has_value());
    const Image beside = Image::open(dir.path() / "m.originals.dll");
    CB_CHECK_EQ(beside.sections().size(), image.sections().size() + 1);
    const cb::formats::pe::Section& added = beside.sections().back();
    const auto start = static_cast<std::uint32_t>(beside.header().image_base + added.virtual_address);
    CB_CHECK_EQ(after + word(beside.data(), site + 1), start);
    const std::span<const std::uint8_t> code = std::span<const std::uint8_t>(beside.data()).subspan(added.raw_ptr);
    CB_CHECK_EQ(int(code[0]), 0xB8);    // mov eax, ...
    CB_CHECK_EQ(int(code[5]), 0xBA);    // mov edx, ... (ECX holds its argument)
    CB_CHECK_EQ(int(code[10]), 0xE9);   // jmp
    CB_CHECK_EQ(start + 15 + word(code, 11), 0x12345678u);
});

// ... and with its arguments, whichever registers its declaration says they are in.
CB_TEST("verify.win32.registers_that_hold_arguments", [] {
    const std::string_view header =
        "int4 sub_1(int4 in_edx);\n#pragma aux sub_1 \"_*\" parm routine [edx] value [eax] modify exact [eax ecx edx];\n"
        "int4 __cdecl sub_2();\n#pragma aux sub_2 \"_*\" parm caller [eax] value [eax] modify exact [eax ecx edx];\n"
        "int4 sub_3(int4 in_eax,int4 in_edx,int4 a1);\n#pragma aux sub_3 \"_*\" parm routine [eax] [edx] value [ecx] modify exact [eax ecx edx];\n"
        "int4 sub_4(int4 self,int4 a1);\n#pragma aux sub_4 \"_*\" parm routine [ecx] [edx] value [eax] modify [eax ecx edx];\n"
        "int4 sub_5(int4 self,int4 a1);\n#pragma aux sub_5 \"_*\" parm routine [ecx] value [eax] modify [eax ecx edx];\n"
        "int4 sub_6(int4 in_esi);\n#pragma aux sub_6 \"_*\" parm routine [esi] value [eax] modify exact [eax ecx edx];\n"
        "int8 sub_7(int8 a);\n#pragma aux sub_7 parm [edx eax] [cl] value [edx eax];\n"
        "int4 sub_8(int4 a1);\n#pragma aux sub_8 \"_*\" value [eax] modify [eax ecx edx];\n"
        "int4 sub_10(int4 a1);\n";
    const auto given = [&](std::string_view name, std::string_view declaration = "") { return Win32Lane::registers_given(header, declaration, name); };
    using L = Win32Lane;
    CB_CHECK_EQ(given("sub_1"), std::uint32_t(L::kInEdx));
    CB_CHECK_EQ(given("sub_2"), std::uint32_t(L::kInEax));
    CB_CHECK_EQ(given("sub_3"), std::uint32_t(L::kInEax | L::kInEdx));   // (ECX has the result, not an argument)
    CB_CHECK_EQ(given("sub_4"), std::uint32_t(L::kInEcx | L::kInEdx));
    CB_CHECK_EQ(given("sub_5"), std::uint32_t(L::kInEcx));               // (the other on the stack)
    CB_CHECK_EQ(given("sub_6"), 0u);
    CB_CHECK_EQ(given("sub_7"), std::uint32_t(L::kInEax | L::kInEcx | L::kInEdx));
    CB_CHECK_EQ(given("sub_8"), 0u);
    CB_CHECK_EQ(given("sub_10", "int4 sub_10(int4 a1);"), 0u);           // (nor is it sub_1)
    CB_CHECK_EQ(given("f"), 0u);
    CB_CHECK_EQ(given("f", "int4 __fastcall f(int4 a,int4 b,int4 c);"), std::uint32_t(L::kInEcx | L::kInEdx));
    CB_CHECK_EQ(given("f", "int4 __fastcall f(double d,char *p);"), std::uint32_t(L::kInEcx));
    CB_CHECK_EQ(given("f", "int4 __fastcall f(void);"), 0u);
});

// A function whose C never gave the argument its callee takes in EDX can have the right value there by chance: found where the callee's declaration does not
// say so, and judged by what it does where it does.
CB_TEST("verify.win32.a_register_nobody_declared_is_still_found", [] {
    using cb::formats::pe::Image;
    cb::emulate::pcode::LifterSet lifters(cb::emulate::pcode::PcodeConfig::from_environment(cb::fs::executable_path().parent_path(), cb::testing::data_path("decompile/engine/languages")));
    if (lifters.get(cb::emulate::pcode::Mode::X86Flat32) == nullptr) throw cb::testing::Skipped("no x86 lifter");
    const cb::fs::ScopedTempDir dir("cb_win32_undeclared");
    const std::filesystem::path module = cb::testing::data_path("formats/testdata/lz32.dll");
    const std::vector<std::uint32_t> functions = Win32Lane::functions(module);
    std::vector<std::uint32_t> large;   // two with room
    for (std::size_t i = 0; i + 1 < functions.size() && large.size() < 2; ++i)
        if (functions[i + 1] - functions[i] >= 0x20) large.push_back(functions[i]);
    CB_CHECK_EQ(large.size(), std::size_t(2));
    if (large.size() != 2) return;
    const std::uint32_t caller = large[0], callee = large[1];
    const auto build = [&](const char* name) {
        const Image image = Image::open(module);
        cb::Bytes bytes(image.data().begin(), image.data().end());
        const auto put = [&](std::uint32_t at, const cb::Bytes& code) {
            const auto rva = static_cast<std::uint32_t>(at - image.header().image_base);
            for (const cb::formats::pe::Section& s : image.sections())
                if (rva >= s.virtual_address && rva < s.virtual_address + s.raw_size) std::ranges::copy(code, bytes.begin() + (s.raw_ptr + (rva - s.virtual_address)));
        };
        const std::uint32_t away = callee - (caller + 10);
        put(caller, {0xBA, 5, 0, 0, 0, 0xE8, std::uint8_t(away), std::uint8_t(away >> 8), std::uint8_t(away >> 16), std::uint8_t(away >> 24), 0xC3});   // mov edx, 5; call; ret
        put(callee, {0x89, 0xD0, 0xC3});                                                                                                                // mov eax, edx; ret
        cb::fs::write_file(dir.path() / name, bytes);
        return dir.path() / name;
    };
    const std::filesystem::path original = build("original.dll"), rebuilt = build("m.dll");
    Win32Lane::Services services{.lifters = &lifters};
    services.tracer.resolve = [](std::string_view name) { return std::filesystem::path(std::string(name)); };
    const Win32Lane lane(services);
    const auto judged = [&](std::uint32_t given) {
        cb::jobs::TokenWriter handed;
        handed.integer(0).integer(0).integer(2);
        for (const std::uint32_t f : large)
            handed.text(f == caller ? "caller" : "callee").text(std::format("{:x}", f)).integer(f).text(cb::fs::to_text(rebuilt)).integer(f).integer(0).integer(f == callee ? given : 0).integer(0);
        cb::verify::lanes::Built made;
        made.handed = handed.str();
        const std::optional<cb::verify::lanes::Built> beside = lane.with_originals(made, {"callee"}, original);
        CB_CHECK(beside.has_value());
        return beside ? beside->judge("caller").verdict : cb::store::Verdict::Inconclusive;
    };
    CB_CHECK(judged(0) == cb::store::Verdict::Divergent);
    CB_CHECK(judged(Win32Lane::kInEcx) == cb::store::Verdict::Divergent);
    CB_CHECK(cb::store::is_good(judged(Win32Lane::kInEdx)));
});

// Code a program keeps in its data is not what a run finds there (zeros, or landing pads): an input that leads there says nothing of either build.
CB_TEST("verify.win32.a_run_into_the_modules_data_is_no_observation", [] {
    using cb::formats::pe::Image;
    cb::emulate::pcode::LifterSet lifters(cb::emulate::pcode::PcodeConfig::from_environment(cb::fs::executable_path().parent_path(), cb::testing::data_path("decompile/engine/languages")));
    if (lifters.get(cb::emulate::pcode::Mode::X86Flat32) == nullptr) throw cb::testing::Skipped("no x86 lifter");
    const cb::fs::ScopedTempDir dir("cb_win32_in_data");
    const std::filesystem::path module = cb::testing::data_path("formats/testdata/lz32.dll");
    const Image image = Image::open(module);
    const std::vector<std::uint32_t> functions = Win32Lane::functions(module);
    std::uint32_t at = 0, data = 0;
    for (std::size_t i = 0; i + 1 < functions.size() && at == 0; ++i)
        if (functions[i + 1] - functions[i] >= 0x20) at = functions[i];
    for (const cb::formats::pe::Section& s : image.sections())
        if (data == 0 && (s.characteristics & 0x80000000u) != 0 && !s.is_code()) data = static_cast<std::uint32_t>(image.header().image_base + s.virtual_address);
    CB_CHECK(at != 0 && data != 0);
    if (at == 0 || data == 0) return;
    const auto with = [&](const char* name, const cb::Bytes& code) {
        cb::Bytes bytes(image.data().begin(), image.data().end());
        const auto rva = static_cast<std::uint32_t>(at - image.header().image_base);
        for (const cb::formats::pe::Section& s : image.sections())
            if (rva >= s.virtual_address && rva < s.virtual_address + s.raw_size) std::ranges::copy(code, bytes.begin() + (s.raw_ptr + (rva - s.virtual_address)));
        cb::fs::write_file(dir.path() / name, bytes);
        return dir.path() / name;
    };
    const std::uint8_t b0 = std::uint8_t(data), b1 = std::uint8_t(data >> 8), b2 = std::uint8_t(data >> 16), b3 = std::uint8_t(data >> 24);
    // where the word of the data is not 0: go there; else, for the second pair, back with 0
    const auto judged = [&](const cb::Bytes& original, const cb::Bytes& rebuilt) {
        Win32Lane::Services services{.lifters = &lifters};
        services.tracer.resolve = [](std::string_view name) { return std::filesystem::path(std::string(name)); };
        const Win32Lane::Context context(services, with("original.dll", original));
        Win32Lane::Item item;
        item.key = std::format("{:x}", at), item.va = at, item.dll = with("m.dll", rebuilt), item.entry = at;
        return Win32Lane::judge_function(context, item);
    };
    const cb::Bytes always = {0xB8, b0, b1, b2, b3, 0xFF, 0xE0};                                                            // mov eax, data; jmp eax
    const cb::Bytes sometimes = {0xB8, b0, b1, b2, b3, 0x83, 0x38, 0x00, 0x74, 0x02, 0xFF, 0xE0, 0x31, 0xC0, 0xC3};         // ... cmp dword [eax], 0; je +2; jmp eax; xor eax, eax; ret
    const cb::store::Judgement never = judged(always, always);
    CB_CHECK(never.verdict == cb::store::Verdict::Inconclusive);
    CB_CHECK(never.reason.find("call-into-data") != std::string::npos);
    CB_CHECK(cb::store::is_good(judged(sometimes, {0x31, 0xC0, 0xC3}).verdict));                                            // (by its other inputs)
    CB_CHECK(judged(sometimes, {0x31, 0xC0, 0x40, 0xC3}).verdict == cb::store::Verdict::Divergent);
    // a rebuild that goes there where the original does not is different, not excused: always, and on some inputs only
    CB_CHECK(judged({0x31, 0xC0, 0xC3}, always).verdict == cb::store::Verdict::Divergent);
    CB_CHECK(judged({0x31, 0xC0, 0xC3}, sometimes).verdict == cb::store::Verdict::Divergent);
});

// A constant among the code is the file's on every input: C that has its value written out is right, and a call through it goes where the file says.
CB_TEST("verify.win32.no_input_changes_a_constant_among_the_code", [] {
    using cb::formats::pe::Image;
    cb::emulate::pcode::LifterSet lifters(cb::emulate::pcode::PcodeConfig::from_environment(cb::fs::executable_path().parent_path(), cb::testing::data_path("decompile/engine/languages")));
    if (lifters.get(cb::emulate::pcode::Mode::X86Flat32) == nullptr) throw cb::testing::Skipped("no x86 lifter");
    const cb::fs::ScopedTempDir dir("cb_win32_fixed");
    const std::filesystem::path module = cb::testing::data_path("formats/testdata/lz32.dll");
    const Image image = Image::open(module);
    const std::vector<std::uint32_t> functions = Win32Lane::functions(module);
    std::uint32_t at = 0, data = 0;
    for (std::size_t i = 0; i + 1 < functions.size() && at == 0; ++i)
        if (functions[i + 1] - functions[i] >= 0x20) at = functions[i];
    for (const cb::formats::pe::Section& s : image.sections())
        if (data == 0 && (s.characteristics & 0x80000000u) != 0 && !s.is_code()) data = static_cast<std::uint32_t>(image.header().image_base + s.virtual_address);
    CB_CHECK(at != 0 && data != 0);
    if (at == 0 || data == 0) return;
    const auto word = [](std::uint32_t v) { return cb::Bytes{std::uint8_t(v), std::uint8_t(v >> 8), std::uint8_t(v >> 16), std::uint8_t(v >> 24)}; };
    const auto code = [&](cb::Bytes before, std::uint32_t operand, std::uint32_t constant) {   // an instruction with a dword, ret, and the constant 16 bytes in
        for (const std::uint8_t b : word(operand)) before.push_back(b);
        before.push_back(0xC3);
        before.resize(16, 0xCC);
        for (const std::uint8_t b : word(constant)) before.push_back(b);
        return before;
    };
    bool writable = false;   // whether the header says the code can be written
    const auto with = [&](const char* name, const cb::Bytes& body) {
        cb::Bytes bytes(image.data().begin(), image.data().end());
        if (writable) {
            const std::size_t header = bytes[0x3C] | std::size_t{bytes[0x3D]} << 8;
            const std::size_t table = header + 24 + (bytes[header + 20] | std::size_t{bytes[header + 21]} << 8);
            for (std::size_t i = 0; i < image.sections().size(); ++i)
                if (image.sections()[i].is_code()) bytes[table + 40 * i + 39] |= 0x80;
        }
        const auto rva = static_cast<std::uint32_t>(at - image.header().image_base);
        for (const cb::formats::pe::Section& s : image.sections())
            if (rva >= s.virtual_address && rva < s.virtual_address + s.raw_size) std::ranges::copy(body, bytes.begin() + (s.raw_ptr + (rva - s.virtual_address)));
        cb::fs::write_file(dir.path() / name, bytes);
        return dir.path() / name;
    };
    const auto judged = [&](const cb::Bytes& original, const cb::Bytes& rebuilt) {
        Win32Lane::Services services{.lifters = &lifters};
        services.tracer.resolve = [](std::string_view name) { return std::filesystem::path(std::string(name)); };
        const Win32Lane::Context context(services, with("original.dll", original));
        CB_CHECK_EQ(context.is_fixed(at), !writable);
        CB_CHECK(!context.is_fixed(data));
        Win32Lane::Item item;
        item.key = std::format("{:x}", at), item.va = at, item.dll = with("m.dll", rebuilt), item.entry = at;
        return Win32Lane::judge_function(context, item);
    };
    const cb::Bytes reads = code({0xA1}, at + 16, 7);                                            // mov eax, [at + 16]; ret
    CB_CHECK(judged(reads, code({0xB8}, 7, 7)).verdict == cb::store::Verdict::Equivalent);       // mov eax, 7; ret
    CB_CHECK(judged(reads, code({0xB8}, 8, 7)).verdict == cb::store::Verdict::Divergent);
    // (an address kept there is the file's too: a module is run where its header says)
    CB_CHECK(judged(code({0xA1}, at + 16, data), code({0xB8}, data, data)).verdict == cb::store::Verdict::Equivalent);
    writable = true;   // the program may write there, so inputs do
    CB_CHECK(judged(reads, code({0xB8}, 7, 7)).verdict == cb::store::Verdict::Divergent);
    writable = false;
    const cb::Bytes calls = code({0xFF, 0x15}, at + 16, data);                                   // call [at + 16]; ret
    const cb::store::Judgement led = judged(calls, calls);
    CB_CHECK(led.verdict == cb::store::Verdict::Inconclusive);
    CB_CHECK(led.reason.find("call-into-data") != std::string::npos);
    // the inputs guessed from what a run compared are held to it as well: of a word in the data the value asked for is found, of the constant never
    const auto guessed = [&](std::uint32_t place) {
        cb::Bytes body = {0x81, 0x3D};                                                           // cmp dword [place], 1234567h; jne +6; mov eax, 1; ret; xor eax, eax; ret
        for (const std::uint8_t b : word(place)) body.push_back(b);
        for (const std::uint8_t b : cb::Bytes{0x67, 0x45, 0x23, 0x01, 0x75, 0x06, 0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3, 0x31, 0xC0, 0xC3, 0xCC, 0xCC, 0xCC, 0x08, 0x00, 0x00, 0x00}) body.push_back(b);
        Win32Lane::Services services{.lifters = &lifters};
        services.tracer.resolve = [](std::string_view name) { return std::filesystem::path(std::string(name)); };
        const Win32Lane::Context context(services, with("original.dll", body));
        const auto found = [&](const Vector& v) { return cb::verify::lanes::win32::fingerprint(context, context.original, at, v).ret == std::optional<std::int64_t>(1); };
        Vector given = Win32Lane::vectors().front();                                             // (one that says outright what is there)
        given.mem_init = std::vector<cb::verify::guided::MemInit>{{place, word(0x1234567)}};
        Vector seed = Win32Lane::vectors().front();                                              // (the page is there: what is compared in one that is not is not logged)
        seed.mem_init = std::vector<cb::verify::guided::MemInit>{{data + 8, word(0)}};
        const bool outright = found(given), by_guess = std::ranges::any_of(cb::verify::lanes::win32::guided_vectors(context, at, {seed}, {}), found);
        CB_CHECK_EQ(outright, by_guess);
        return by_guess;
    };
    CB_CHECK(guessed(data));
    CB_CHECK(!guessed(at + 24));
});

// So is one in a section of its own that cannot be written, for the original and for a rebuild that reads it at its old place.
CB_TEST("verify.win32.a_constant_outside_the_code_is_the_files", [] {
    using cb::formats::pe::Image;
    cb::emulate::pcode::LifterSet lifters(cb::emulate::pcode::PcodeConfig::from_environment(cb::fs::executable_path().parent_path(), cb::testing::data_path("decompile/engine/languages")));
    if (lifters.get(cb::emulate::pcode::Mode::X86Flat32) == nullptr) throw cb::testing::Skipped("no x86 lifter");
    const cb::fs::ScopedTempDir dir("cb_win32_constants");
    const std::filesystem::path module = cb::testing::data_path("formats/testdata/lz32.dll");
    const Image image = Image::open(module);
    const std::vector<std::uint32_t> functions = Win32Lane::functions(module);
    std::uint32_t at = 0;
    for (std::size_t i = 0; i + 1 < functions.size() && at == 0; ++i)
        if (functions[i + 1] - functions[i] >= 0x20) at = functions[i];
    const auto section = std::ranges::find_if(image.sections(), [](const cb::formats::pe::Section& s) { return (s.characteristics & 0x80000000u) == 0 && !s.is_code() && s.name == ".rsrc"; });
    CB_CHECK(at != 0 && section != image.sections().end());
    if (at == 0 || section == image.sections().end()) return;
    constexpr std::uint32_t kValue = 0x1234567;
    const std::uint32_t place = static_cast<std::uint32_t>(image.header().image_base) + section->virtual_address + 0x20;
    const auto word = [](std::uint32_t v) { return cb::Bytes{std::uint8_t(v), std::uint8_t(v >> 8), std::uint8_t(v >> 16), std::uint8_t(v >> 24)}; };
    const auto with = [&](const char* name, std::uint8_t opcode, std::uint32_t operand) {   // an instruction with a dword, ret; and the constant in its section
        cb::Bytes body = {opcode};
        for (const std::uint8_t b : word(operand)) body.push_back(b);
        body.push_back(0xC3);
        cb::Bytes bytes(image.data().begin(), image.data().end());
        const auto rva = static_cast<std::uint32_t>(at - image.header().image_base);
        for (const cb::formats::pe::Section& s : image.sections())
            if (rva >= s.virtual_address && rva < s.virtual_address + s.raw_size) std::ranges::copy(body, bytes.begin() + (s.raw_ptr + (rva - s.virtual_address)));
        std::ranges::copy(word(kValue), bytes.begin() + section->raw_ptr + 0x20);
        cb::fs::write_file(dir.path() / name, bytes);
        return dir.path() / name;
    };
    Win32Lane::Services services{.lifters = &lifters};
    services.tracer.resolve = [](std::string_view name) { return std::filesystem::path(std::string(name)); };
    const Win32Lane::Context context(services, with("original.dll", 0xA1, place));             // mov eax, [place]; ret
    CB_CHECK(context.is_fixed(place));
    const auto judged = [&](const char* name, std::uint8_t opcode, std::uint32_t operand) {
        Win32Lane::Item item;
        item.key = std::format("{:x}", at), item.va = at, item.dll = with(name, opcode, operand), item.entry = at;
        return Win32Lane::judge_function(context, item).verdict;
    };
    CB_CHECK(judged("same.dll", 0xA1, place) == cb::store::Verdict::Equivalent);
    CB_CHECK(judged("value.dll", 0xB8, kValue) == cb::store::Verdict::Equivalent);             // mov eax, value; ret
    CB_CHECK(judged("zero.dll", 0xB8, 0) == cb::store::Verdict::Divergent);                    // (what both sides read there before)
    CB_CHECK(judged("other.dll", 0xB8, kValue + 1) == cb::store::Verdict::Divergent);
    Vector told = Win32Lane::vectors().front();                                                // (an input that says something else is there)
    told.mem_init = std::vector<cb::verify::guided::MemInit>{{place, word(5)}};
    CB_CHECK(cb::verify::lanes::win32::fingerprint(context, context.original, at, told).ret == std::optional<std::int64_t>(kValue));
});

// A double is eight bytes: its upper half, which is all there is of 1.0 and 2.0, is compared, and two stores of four bytes are as good
// (also where a pointer of the inputs is so high that the bytes go on at address 0).
CB_TEST("verify.win32.the_upper_half_of_a_double_is_compared", [] {
    using cb::formats::pe::Image;
    const cb::fs::ScopedTempDir dir("cb_win32_doubles");
    const std::filesystem::path module = cb::testing::data_path("formats/testdata/lz32.dll");
    const Image image = Image::open(module);
    const std::vector<std::uint32_t> functions = Win32Lane::functions(module);
    std::uint32_t at = 0;
    for (std::size_t i = 0; i + 1 < functions.size() && at == 0; ++i)
        if (functions[i + 1] - functions[i] >= 0x20) at = functions[i];
    CB_CHECK(at != 0);
    if (at == 0) return;
    const auto with = [&](const char* name, std::initializer_list<std::uint8_t> store) {   // mov ecx, [esp+4]; the store; ret
        cb::Bytes body = {0x8B, 0x4C, 0x24, 0x04};
        body.insert(body.end(), store);
        body.push_back(0xC3);
        cb::Bytes bytes(image.data().begin(), image.data().end());
        const auto rva = static_cast<std::uint32_t>(at - image.header().image_base);
        for (const cb::formats::pe::Section& s : image.sections())
            if (rva >= s.virtual_address && rva < s.virtual_address + s.raw_size) std::ranges::copy(body, bytes.begin() + (s.raw_ptr + (rva - s.virtual_address)));
        cb::fs::write_file(dir.path() / name, bytes);
        return dir.path() / name;
    };
    Win32Lane::Services services;
    services.tracer.resolve = [](std::string_view name) { return std::filesystem::path(std::string(name)); };
    const Win32Lane::Context context(services, with("original.dll", {0xD9, 0xE8, 0xDD, 0x19}));   // fld1; fstp qword [ecx]
    const auto judged = [&](const char* name, std::initializer_list<std::uint8_t> store) {
        Win32Lane::Item item;
        item.key = std::format("{:x}", at), item.va = at, item.dll = with(name, store), item.entry = at;
        return Win32Lane::judge_function(context, item).verdict;
    };
    CB_CHECK(judged("two.dll", {0xD9, 0xE8, 0xDC, 0xC0, 0xDD, 0x19}) == cb::store::Verdict::Divergent);   // fld1; fadd st0, st0; fstp qword [ecx]
    CB_CHECK(judged("halves.dll", {0xC7, 0x01, 0x00, 0x00, 0x00, 0x00, 0xC7, 0x41, 0x04, 0x00, 0x00, 0xF0, 0x3F}) == cb::store::Verdict::Equivalent);   // mov dword [ecx], 0; mov dword [ecx+4], 3FF00000h
});

// What a function called through a pointer is given is compared, whoever takes it off the stack.
CB_TEST("verify.win32.the_arguments_of_a_call_through_a_pointer_are_compared", [] {
    using cb::formats::pe::Image;
    const cb::fs::ScopedTempDir dir("cb_win32_pointers");
    const std::filesystem::path module = cb::testing::data_path("formats/testdata/lz32.dll");
    const Image image = Image::open(module);
    const std::vector<std::uint32_t> functions = Win32Lane::functions(module);
    std::uint32_t at = 0;
    for (std::size_t i = 0; i + 1 < functions.size() && at == 0; ++i)
        if (functions[i + 1] - functions[i] >= 0x20) at = functions[i];
    CB_CHECK(at != 0);
    if (at == 0) return;
    const auto with = [&](const std::string& name, std::initializer_list<std::uint8_t> pushes, std::uint8_t removes, bool frame) {
        cb::Bytes body = frame ? cb::Bytes{0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08} : cb::Bytes{0x8B, 0x44, 0x24, 0x04};   // mov eax, its argument
        for (const std::uint8_t value : pushes) body.insert(body.end(), {0x6A, value});
        const auto call = static_cast<std::uint32_t>(at + body.size());
        body.insert(body.end(), {0xFF, 0xD0});                                             // call eax
        if (removes != 0) body.insert(body.end(), {0x83, 0xC4, removes});                  // add esp, removes
        if (frame) body.insert(body.end(), {0x8B, 0xE5, 0x5D});                            // mov esp, ebp / pop ebp
        body.push_back(0xC3);
        cb::Bytes bytes(image.data().begin(), image.data().end());
        const auto rva = static_cast<std::uint32_t>(at - image.header().image_base);
        for (const cb::formats::pe::Section& s : image.sections())
            if (rva >= s.virtual_address && rva < s.virtual_address + s.raw_size) std::ranges::copy(body, bytes.begin() + (s.raw_ptr + (rva - s.virtual_address)));
        cb::fs::write_file(dir.path() / name, bytes);
        return std::pair(dir.path() / name, call);
    };
    Win32Lane::Services services;
    services.tracer.resolve = [](std::string_view name) { return std::filesystem::path(std::string(name)); };
    using cb::store::Verdict;
    for (const bool frame : {false, true}) {
        for (const bool c_function : {false, true}) {
            const std::string kind = std::format("{}{}", frame ? "frame" : "bare", c_function ? "_c" : "");
            const auto [original, call] = with(kind + ".dll", {2, 1}, c_function ? 8 : 0, frame);
            Win32Lane::Context context(services, original);
            context.pointer_calls[call] = c_function ? -3 : 2;
            const auto judged = [&](const char* name, std::initializer_list<std::uint8_t> pushes) {
                Win32Lane::Item item;
                item.key = std::format("{:x}", at), item.va = at, item.entry = at;
                item.dll = with(kind + name, pushes, static_cast<std::uint8_t>(c_function ? 4 * pushes.size() : 0), frame).first;
                return Win32Lane::judge_function(context, item).verdict;
            };
            CB_CHECK(judged("_same.dll", {2, 1}) == Verdict::Equivalent);
            CB_CHECK(judged("_value.dll", {3, 1}) == Verdict::Divergent);
            CB_CHECK(judged("_fewer.dll", {1}) == Verdict::Divergent);
            // (one too many changes nothing where the stack is put right afterwards, here as in Windows)
            CB_CHECK(judged("_more.dll", {9, 2, 1}) == (frame || c_function ? Verdict::Equivalent : Verdict::Divergent));
        }
    }
});

// A function that sets AL alone returns a byte: what its caller left in the rest of EAX is not its result. One that sets all of EAX returns all of it.
CB_TEST("verify.win32.a_result_of_one_byte_is_compared_as_one", [] {
    using cb::formats::pe::Image;
    const cb::fs::ScopedTempDir dir("cb_win32_bytes");
    const std::filesystem::path module = cb::testing::data_path("formats/testdata/lz32.dll");
    const Image image = Image::open(module);
    const std::vector<std::uint32_t> functions = Win32Lane::functions(module);
    std::uint32_t at = 0;
    for (std::size_t i = 0; i + 1 < functions.size() && at == 0; ++i)
        if (functions[i + 1] - functions[i] >= 0x20) at = functions[i];
    CB_CHECK(at != 0);
    if (at == 0) return;
    const auto with = [&](const char* name, std::initializer_list<std::uint8_t> body) {
        cb::Bytes bytes(image.data().begin(), image.data().end());
        const auto rva = static_cast<std::uint32_t>(at - image.header().image_base);
        for (const cb::formats::pe::Section& s : image.sections())
            if (rva >= s.virtual_address && rva < s.virtual_address + s.raw_size) std::ranges::copy(body, bytes.begin() + (s.raw_ptr + (rva - s.virtual_address)));
        cb::fs::write_file(dir.path() / name, bytes);
        return dir.path() / name;
    };
    Win32Lane::Services services;
    services.tracer.resolve = [](std::string_view name) { return std::filesystem::path(std::string(name)); };
    const auto judged = [&](const Win32Lane::Context& context, const char* name, std::initializer_list<std::uint8_t> body) {
        Win32Lane::Item item;
        item.key = std::format("{:x}", at), item.va = at, item.dll = with(name, body), item.entry = at;
        return Win32Lane::judge_function(context, item).verdict;
    };
    const Win32Lane::Context byte(services, with("byte.dll", {0x30, 0xC0, 0xC3}));                                   // xor al, al; ret
    CB_CHECK(judged(byte, "upper.dll", {0x83, 0xC8, 0xFF, 0xB0, 0x00, 0xC3}) == cb::store::Verdict::Equivalent);     // or eax, -1; mov al, 0; ret
    CB_CHECK(judged(byte, "one.dll", {0xB0, 0x01, 0xC3}) == cb::store::Verdict::Divergent);                          // mov al, 1; ret
    const Win32Lane::Context whole(services, with("whole.dll", {0x31, 0xC0, 0xC3}));                                 // xor eax, eax; ret
    CB_CHECK(judged(whole, "part.dll", {0x83, 0xC8, 0xFF, 0xB0, 0x00, 0xC3}) == cb::store::Verdict::Divergent);
});

// A byte the inputs put in memory has no sign: one that is taken with a sign where the original takes it without is asked for with one.
CB_TEST("verify.win32.a_value_is_tried_with_its_sign_turned", [] {
    using cb::formats::pe::Image;
    cb::emulate::pcode::LifterSet lifters(cb::emulate::pcode::PcodeConfig::from_environment(cb::fs::executable_path().parent_path(), cb::testing::data_path("decompile/engine/languages")));
    if (lifters.get(cb::emulate::pcode::Mode::X86Flat32) == nullptr) throw cb::testing::Skipped("no x86 lifter");
    const cb::fs::ScopedTempDir dir("cb_win32_signs");
    const std::filesystem::path module = cb::testing::data_path("formats/testdata/lz32.dll");
    const Image image = Image::open(module);
    const std::vector<std::uint32_t> functions = Win32Lane::functions(module);
    std::uint32_t at = 0;
    for (std::size_t i = 0; i + 1 < functions.size() && at == 0; ++i)
        if (functions[i + 1] - functions[i] >= 0x20) at = functions[i];
    CB_CHECK(at != 0);
    if (at == 0) return;
    const auto with = [&](const char* name, std::uint8_t extension) {   // mov ecx, [esp+4]; movzx or movsx eax, byte [ecx]; ret
        const cb::Bytes body = {0x8B, 0x4C, 0x24, 0x04, 0x0F, extension, 0x01, 0xC3};
        cb::Bytes bytes(image.data().begin(), image.data().end());
        const auto rva = static_cast<std::uint32_t>(at - image.header().image_base);
        for (const cb::formats::pe::Section& s : image.sections())
            if (rva >= s.virtual_address && rva < s.virtual_address + s.raw_size) std::ranges::copy(body, bytes.begin() + (s.raw_ptr + (rva - s.virtual_address)));
        cb::fs::write_file(dir.path() / name, bytes);
        return dir.path() / name;
    };
    Win32Lane::Services services{.lifters = &lifters};
    services.tracer.resolve = [](std::string_view name) { return std::filesystem::path(std::string(name)); };
    const Win32Lane::Context context(services, with("original.dll", 0xB6));
    const auto judged = [&](const char* name, std::uint8_t extension) {
        Win32Lane::Item item;
        item.key = std::format("{:x}", at), item.va = at, item.dll = with(name, extension), item.entry = at;
        return Win32Lane::judge_function(context, item).verdict;
    };
    CB_CHECK(judged("same.dll", 0xB6) == cb::store::Verdict::Equivalent);
    CB_CHECK(judged("signed.dll", 0xBE) == cb::store::Verdict::Divergent);
});

// A function hands on a local of its own that it never wrote: what an earlier call left at that place, which each compiler lays out in its own way.
CB_TEST("verify.win32.an_argument_that_an_earlier_call_left_is_no_difference", [] {
    using cb::formats::pe::Image;
    cb::emulate::pcode::LifterSet lifters(cb::emulate::pcode::PcodeConfig::from_environment(cb::fs::executable_path().parent_path(), cb::testing::data_path("decompile/engine/languages")));
    if (lifters.get(cb::emulate::pcode::Mode::X86Flat32) == nullptr) throw cb::testing::Skipped("no x86 lifter");
    const cb::fs::ScopedTempDir dir("cb_win32_leftovers");
    const std::filesystem::path module = cb::testing::data_path("formats/testdata/lz32.dll");
    const Image image = Image::open(module);
    const std::vector<std::uint32_t> functions = Win32Lane::functions(module);
    std::vector<std::uint32_t> places;   // three functions with room: the one judged, one that leaves a number behind, one that hands it on
    for (std::size_t i = 0; i + 1 < functions.size() && places.size() < 3; ++i)
        if (functions[i + 1] - functions[i] >= 0x20) places.push_back(functions[i]);
    std::uint32_t slot = 0;
    const auto carve = cb::formats::pe_functions::PeCarve::open(module);
    for (const auto& import : carve.imports())
        if (slot == 0 && import.second.name == "GlobalFree") slot = import.first;
    CB_CHECK_EQ(places.size(), 3u);
    CB_CHECK(slot != 0);
    if (places.size() != 3 || slot == 0) return;
    const auto [at, leaves, hands] = std::tuple(places[0], places[1], places[2]);
    const auto dword = [](cb::Bytes& to, std::uint32_t v) { for (int i = 0; i < 4; ++i) to.push_back(std::uint8_t(v >> (8 * i))); };
    enum class Own { No, Written, Counted };   // what the third does with its local before it hands it on
    const auto with = [&](const char* name, std::uint32_t left, Own own, std::uint32_t handle = 0) {
        cb::Bytes bytes(image.data().begin(), image.data().end());
        const auto put = [&](std::uint32_t va, const cb::Bytes& body) {
            const auto rva = static_cast<std::uint32_t>(va - image.header().image_base);
            for (const cb::formats::pe::Section& s : image.sections())
                if (rva >= s.virtual_address && rva < s.virtual_address + s.raw_size) std::ranges::copy(body, bytes.begin() + (s.raw_ptr + (rva - s.virtual_address)));
        };
        cb::Bytes first = {0xE8};                                          // call leaves; call hands; ret
        dword(first, leaves - (at + 5));
        first.push_back(0xE8);
        dword(first, hands - (at + 10));
        first.push_back(0xC3);
        put(at, first);
        cb::Bytes second = {0xC7, 0x44, 0x24, 0xF4};                       // mov dword [esp-12], left; ret
        dword(second, left);
        second.push_back(0xC3);
        put(leaves, second);
        cb::Bytes third = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08};            // push ebp; mov ebp, esp; sub esp, 8
        if (own == Own::Written) third.insert(third.end(), {0xC7, 0x45, 0xF8}), dword(third, handle);   // mov dword [ebp-8], handle
        if (own == Own::Counted) third.insert(third.end(), {0xFF, 0x45, 0xF8});                          // inc dword [ebp-8]
        third.insert(third.end(), {0xFF, 0x75, 0xF8, 0xFF, 0x15});         // push dword [ebp-8]; call [GlobalFree]
        dword(third, slot);
        third.insert(third.end(), {0xC9, 0xC3});                           // leave; ret
        put(hands, third);
        cb::fs::write_file(dir.path() / name, bytes);
        return dir.path() / name;
    };
    Win32Lane::Services services{.lifters = &lifters};
    services.tracer.resolve = [](std::string_view name) { return std::filesystem::path(std::string(name)); };
    services.import_argc = [](std::string_view, std::string_view) -> std::optional<std::int64_t> { return 1; };
    const auto judged = [&](const std::filesystem::path& original, const std::filesystem::path& rebuilt) {
        const Win32Lane::Context context(services, original);
        Win32Lane::Item item;
        item.key = std::format("{:x}", at), item.va = at, item.dll = rebuilt, item.entry = at;
        return Win32Lane::judge_function(context, item).verdict;
    };
    const auto leftover = with("leftover.dll", 0x1234, Own::No), other = with("other.dll", 0x4321, Own::No);
    CB_CHECK(judged(leftover, other) == cb::store::Verdict::Equivalent);
    CB_CHECK(judged(leftover, with("handle.dll", 0x4321, Own::Written, 7)) == cb::store::Verdict::Equivalent);    // (nor what the rebuild gives in its place)
    const auto written = with("written.dll", 0x1234, Own::Written, 7);
    CB_CHECK(judged(written, with("written2.dll", 0x4321, Own::Written, 7)) == cb::store::Verdict::Equivalent);
    CB_CHECK(judged(written, other) == cb::store::Verdict::Divergent);                                            // the original wrote it
    CB_CHECK(judged(written, with("wrong.dll", 0x1234, Own::Written, 8)) == cb::store::Verdict::Divergent);
    // worked out from it: the original itself gives another number with something else there, so such a run says nothing, for the rebuild or against it
    CB_CHECK(judged(with("counted.dll", 0x1234, Own::Counted), with("counted2.dll", 0x4321, Own::Counted)) == cb::store::Verdict::Inconclusive);
});

// Two builds that only ever fault alike, or only ever run on, are not judged; one input that returns is enough to be.
CB_TEST("verify.win32.an_original_that_never_ends_is_not_judged", [] {
    using cb::formats::pe::Image;
    cb::emulate::pcode::LifterSet lifters(cb::emulate::pcode::PcodeConfig::from_environment(cb::fs::executable_path().parent_path(), cb::testing::data_path("decompile/engine/languages")));
    if (lifters.get(cb::emulate::pcode::Mode::X86Flat32) == nullptr) throw cb::testing::Skipped("no x86 lifter");
    const cb::fs::ScopedTempDir dir("cb_win32_no_end");
    const std::filesystem::path module = cb::testing::data_path("formats/testdata/lz32.dll");
    const Image image = Image::open(module);
    const std::vector<std::uint32_t> functions = Win32Lane::functions(module);
    std::uint32_t at = 0;
    for (std::size_t i = 0; i + 1 < functions.size() && at == 0; ++i)
        if (functions[i + 1] - functions[i] >= 0x20) at = functions[i];
    CB_CHECK(at != 0);
    if (at == 0) return;
    const auto with = [&](const char* name, const cb::Bytes& code) {
        cb::Bytes bytes(image.data().begin(), image.data().end());
        const auto rva = static_cast<std::uint32_t>(at - image.header().image_base);
        for (const cb::formats::pe::Section& s : image.sections())
            if (rva >= s.virtual_address && rva < s.virtual_address + s.raw_size) std::ranges::copy(code, bytes.begin() + (s.raw_ptr + (rva - s.virtual_address)));
        cb::fs::write_file(dir.path() / name, bytes);
        return dir.path() / name;
    };
    const auto judged = [&](const cb::Bytes& original, const cb::Bytes& rebuilt) {
        Win32Lane::Services services{.lifters = &lifters};
        services.tracer.resolve = [](std::string_view name) { return std::filesystem::path(std::string(name)); };
        const Win32Lane::Context context(services, with("original.dll", original));
        Win32Lane::Item item;
        item.key = std::format("{:x}", at), item.va = at, item.dll = with("m.dll", rebuilt), item.entry = at;
        return Win32Lane::judge_function(context, item);
    };
    const cb::Bytes faults = {0x0F, 0x0B};                                                      // ud2
    const cb::Bytes endless = {0xEB, 0xFE};                                                     // jmp here
    const cb::Bytes sometimes = {0x83, 0x7C, 0x24, 0x04, 0x00, 0x74, 0x02, 0x0F, 0x0B, 0x31, 0xC0, 0xC3};   // cmp dword [esp+4], 0; je +2; ud2; xor eax, eax; ret
    const cb::store::Judgement never = judged(faults, faults);
    CB_CHECK(never.verdict == cb::store::Verdict::Inconclusive);
    CB_CHECK_EQ(never.reason, std::string("retail: only-faults"));
    CB_CHECK_EQ(judged(endless, endless).reason, std::string("retail: only-cut-off"));
    CB_CHECK(judged(sometimes, sometimes).verdict == cb::store::Verdict::Equivalent);
    CB_CHECK(judged(faults, {0x31, 0xC0, 0xC3}).verdict == cb::store::Verdict::Divergent);      // (a difference is one all the same)
});

CB_TEST("verify.win32.what_never_comes_back", [] {
    CB_CHECK(Win32Lane::never_returns("KERNEL32.EXITPROCESS"));
    CB_CHECK(Win32Lane::never_returns(Win32Lane::normalise_import("KERNEL32.dll!ExitThread")));
    CB_CHECK(Win32Lane::never_returns("MSVCRT.EXIT"));
    CB_CHECK(Win32Lane::never_returns("MSVCRT40._CXXTHROWEXCEPTION"));
    CB_CHECK(!Win32Lane::never_returns("KERNEL32.TERMINATEPROCESS"));
    CB_CHECK(!Win32Lane::never_returns("KERNEL32.RAISEEXCEPTION"));   // (a handler may have it go on)
    CB_CHECK(!Win32Lane::never_returns("OTHER.EXIT"));
});

// What the registry is told, and the profile every verdict's signature carries.
CB_TEST("verify.win32.the_kind", [] {
    Win32Lane::Services services{.lifters = nullptr};
    Win32Lane lane(services);
    CB_CHECK_EQ(lane.name(), "pe");
    CB_CHECK(Win32Lane::traits().per_function);
    const cb::verify::lanes::Profile a = lane.profile("lz32.dll"), b = lane.profile("version.dll");
    CB_CHECK_EQ(a.digest.size(), std::size_t(12));
    CB_CHECK_EQ(a.digest, b.digest);   // one profile for the kind
    CB_CHECK(a.settings.starts_with("win32 rev 81 compare "));
    CB_CHECK(a.settings.find(" paths 0 ") != std::string::npos);   // no lifter: the inputs are guessed, and the profile says so
    // the inputs are part of it: a profile is what a verdict depends on besides the source
    CB_CHECK(a.settings.find("[args 0 0 0 0 0 0 0 0 ret 0]") != std::string::npos);
});

// ---- the shadow and the path explorer on LZ32 ---------------------------------------------------------------------
//
// The lifter is pcodecheck as the pcode tests find it (the environment's, else the one built beside the tests);
// without it these say so and pass.

namespace {

stdfs::path w32sh_pcodecheck() {
    if (auto env = cb::env::get("CB_PCODECHECK"); env && !env->empty()) return *env;
    // (the one build puts pcodecheck.exe beside the test program)
    const stdfs::path beside = cb::fs::executable_path().parent_path() / "pcodecheck.exe";
    return stdfs::exists(beside) ? beside : stdfs::path();
}

// LZ32 as the judge has it: its lifter, the imports' argument counts and the thunk stubs recorded for it.
struct W32ShRig {
    cb::emulate::pcode::LifterSet lifters;
    std::map<std::string, std::optional<std::int64_t>> argc;
    Win32Lane::Services services;
    std::unique_ptr<Win32Lane::Context> context;
    stdfs::path module = cb::testing::data_path("formats/testdata/lz32.dll");

    explicit W32ShRig(const stdfs::path& exe)
        : lifters(cb::emulate::pcode::PcodeConfig::from_environment(exe.parent_path(), stdfs::path(CB_SOURCE_DIR).parent_path() / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages")),
          services{.lifters = &lifters} {
        const Json golden = cb::json::load(data("lz32/verdicts.json"));
        for (const auto& [key, value] : golden["environment"]["argc"].items())
            argc[key] = value.is_null() ? std::nullopt : std::optional<std::int64_t>(value.get<std::int64_t>());
        services.tracer.resolve = [](std::string_view name) { return stdfs::path(std::string(name)); };
        services.import_argc = [this](std::string_view dll, std::string_view name) -> std::optional<std::int64_t> {
            const auto it = argc.find(std::string(dll) + "|" + std::string(name));
            return it != argc.end() ? it->second : std::nullopt;
        };
        context = std::make_unique<Win32Lane::Context>(services, module);
        for (const auto& [hex, name] : golden["stubs"].items()) context->stubs.at[std::stoull(hex, nullptr, 16)] = name.get<std::string>();
        for (const auto& [name, n] : golden["stub_argc"].items())
            context->stubs.argc[name] = n.is_null() ? std::nullopt : std::optional<std::int64_t>(n.get<std::int64_t>());
    }

    bool ready() { return lifters.get(cb::emulate::pcode::Mode::X86Flat32) != nullptr; }
    // The exports (name, address) of the module.
    std::vector<std::pair<std::string, std::uint64_t>> exports() const {
        const cb::formats::pe::Image image = cb::formats::pe::Image::open(module);
        std::vector<std::pair<std::string, std::uint64_t>> out;
        for (const cb::formats::pe::Export& e : image.exports())
            out.emplace_back(e.name.value_or("#" + std::to_string(e.ordinal)), image.optional_header().image_base + e.rva);
        return out;
    }
};

// What the judge compares of a run: its end, steps, the result, the calls out, the stack, the registers kept, the instructions that ran.
std::string w32sh_seen(const cb::emulate::Run& r) {
    std::string out = std::format("{} {} ", r.exit.value_or("-"), r.steps.value_or(0));
    if (const cb::emulate::Register* eax = r.results.find("EAX"); eax != nullptr && std::holds_alternative<std::uint64_t>(*eax))
        out += std::format("eax={:x} ", std::get<std::uint64_t>(*eax));
    for (const cb::emulate::Call& c : r.calls) {
        out += c.name.value_or("?") + "(";
        if (c.args) for (const std::int64_t a : *c.args) out += std::format("{:x},", a);
        out += ");";
    }
    out += std::format(" stack={} kept={} |", r.stack.value_or(-1), r.kept());
    for (const cb::emulate::MemoryWrite& w : r.writes) out += std::format(" {:x}/{}/{:x}", w.address, w.size, w.value);
    out += " |";
    std::vector<std::uint64_t> path = r.path;
    std::sort(path.begin(), path.end());
    for (const std::uint64_t a : path) out += std::format(" {:x}", a);
    return out;
}

}  // namespace

// The 32-bit shadow only watches: LZ32's exports traced with it (one instruction at a time) and without it (the fast tracer) give the judge the
// same run.
CB_TEST("verify.win32.a_32_bit_run_with_its_shadow_is_the_same_run", [] {
    const stdfs::path exe = w32sh_pcodecheck();
    if (exe.empty()) {
        throw cb::testing::Skipped("win32 shadow test: no pcodecheck (decompile/engine)");
    }
    W32ShRig rig(exe);
    if (!rig.ready()) {
        throw cb::testing::Skipped("win32 shadow test: no x86 flat lift");
    }
    const std::vector<Vector> fixed = Win32Lane::vectors(), confirm = Win32Lane::confirm_vectors();
    std::vector<Vector> seeds(fixed.begin() + 1, fixed.end());
    for (std::size_t i = 0; i < 3 && i < confirm.size(); ++i) seeds.push_back(confirm[i]);
    const auto exports = rig.exports();
    CB_CHECK(exports.size() >= 8);
    std::size_t compared = 0, observed = 0;
    for (std::size_t k = 0; k < 8 && k < exports.size(); ++k) {
        for (const Vector& v : seeds) {
            const auto fast = cb::verify::lanes::win32::observed_run(*rig.context, exports[k].second, v, nullptr);
            cb::emulate::native_shadow::Shadow shadow(cb::emulate::native_shadow::Setup::for_lifter(
                cb::emulate::native_shadow::Kind::Flat32, *rig.lifters.get(cb::emulate::pcode::Mode::X86Flat32), {{0x200000, 0x210000}}));
            const auto watched = cb::verify::lanes::win32::observed_run(*rig.context, exports[k].second, v, &shadow);
            CB_CHECK_EQ(fast.has_value(), watched.has_value());
            if (fast && watched) {
                CB_CHECK_EQ(w32sh_seen(*fast), w32sh_seen(*watched));
                ++observed;
            }
            ++compared;
        }
    }
    CB_CHECK(compared >= 8 * 5);
    CB_CHECK(observed > compared / 3);   // many runs are observations: the equality is not between two nothings (the others go back to the wrong place: LZ32's imports
                                         // are numbers, and nothing says here how many arguments they take)
});

// LZOpenFileA through the x86-32-flat p-code: its paths found, said to be all, and each input kept takes one no seed took.
CB_TEST("verify.win32.the_explorer_finds_every_path_of_lzopenfile", [] {
    const stdfs::path exe = w32sh_pcodecheck();
    if (exe.empty()) {
        throw cb::testing::Skipped("win32 explorer test: no pcodecheck (decompile/engine)");
    }
    W32ShRig rig(exe);
    if (!rig.ready()) {
        throw cb::testing::Skipped("win32 explorer test: no x86 flat lift");
    }
    std::uint64_t va = 0;
    for (const auto& [name, address] : rig.exports())
        if (name == "LZOpenFileA") va = address;
    CB_CHECK(va != 0);
    std::vector<Vector> seeds = Win32Lane::vectors();
    for (Vector& v : Win32Lane::confirm_vectors()) seeds.push_back(std::move(v));
    const auto [kept, got] = cb::verify::lanes::win32::explore_vectors(*rig.context, va, seeds, {});
    CB_CHECK(got != nullptr);
    if (!got) return;
    CB_CHECK(got->complete);
    CB_CHECK(got->paths >= 4);
    CB_CHECK(!kept.empty());
    const auto trail_of = [&](const Vector& v) {
        std::vector<std::pair<std::uint64_t, bool>> t;
        const auto o = cb::verify::lanes::win32::branch_run(*rig.context, va, v);
        if (o) for (const auto& b : o->branches) t.emplace_back(b.address, b.taken);
        return t;
    };
    std::set<std::vector<std::pair<std::uint64_t, bool>>> trails;
    for (const Vector& v : seeds) trails.insert(trail_of(v));
    const std::size_t turned = static_cast<std::size_t>(got->turned);   // (these come last, and take the path of the input they are made from)
    CB_CHECK(turned < kept.size());
    if (turned >= kept.size()) return;
    for (const Vector& v : std::span(kept).first(kept.size() - turned)) CB_CHECK(!trails.contains(trail_of(v)));
});

// The original was cut off, and the rebuild ended after fewer steps: what counts is where the original comes to with more of them.
CB_TEST("verify.win32.an_original_cut_off_beside_a_shorter_rebuild_is_run_on", [] {
    using cb::verify::compare::Fingerprint;
    const auto run = [](std::string_view exit, std::int64_t steps, std::int64_t ret, std::vector<std::string> calls) {
        Fingerprint f;
        f.exit = exit, f.steps = steps, f.ret = ret, f.deps = std::move(calls);
        f.truncated = f.exit == cb::verify::compare::kExitTruncated;
        return f;
    };
    const std::string_view cut = cb::verify::compare::kExitTruncated, returned = cb::verify::compare::kExitReturned;
    const Fingerprint a = run(cut, 20000, 0, {"A(1)"}), b = run(returned, 19700, 5, {"A(1)"});
    int runs = 0;
    const auto original = [&](Fingerprint further, Fingerprint on_other_stack) -> Win32Lane::RunOriginal {
        return [&runs, a, further = std::move(further), on_other_stack = std::move(on_other_stack)](const Vector& v) { ++runs; return v.sentinels ? on_other_stack : v.room ? further : a; };
    };
    const auto ended = [&](const Win32Lane::RunOriginal& o, const Fingerprint& rebuilt, std::uint32_t no_result = 0) { return Win32Lane::ended_past_the_limit(o, Vector{}, a, rebuilt, no_result); };
    const Fingerprint end = run(returned, 20400, 5, {"A(1)"}), other_end = run(returned, 20400, 6, {"A(1)"}), more = run(returned, 20400, 5, {"A(1)", "B(2)"});
    const auto differs = [&](const std::optional<Fingerprint>& f) { return f && !f->err && cb::verify::compare::first_difference(a, *f) == cb::verify::compare::Difference::Exit; };
    const auto same = ended(original(end, end), b);
    CB_CHECK(same && !same->err && cb::verify::compare::first_difference(a, *same) == cb::verify::compare::Difference::None);
    CB_CHECK(differs(ended(original(other_end, other_end), b)));                             // it ends with another value
    CB_CHECK(!differs(ended(original(other_end, other_end), b, 0xFFFFFFFFu)));               // (one the C does not give)
    CB_CHECK(differs(ended(original(more, more), b)));                                       // it makes one more call
    CB_CHECK(differs(ended(original(more, other_end), b)) == false);                         // ... or not, by what is left on the stack
    const Fingerprint endless = run(cut, 500000, 0, {"A(1)"}), later = run(returned, 146744, 5, {"A(1)"});
    CB_CHECK(differs(ended(original(endless, endless), b)));                                 // it does not end, whatever the stack holds
    const auto quicker = ended(original(endless, endless), later);                           // two long loops, and the rebuild's is the quicker one: not known
    CB_CHECK(quicker && quicker->err == Win32Lane::kNoEnd);
    CB_CHECK(differs(ended(original(other_end, other_end), later)));
    CB_CHECK(!differs(ended(original(end, end), later)));
    const auto unset = ended(original(endless, run(returned, 300, 0, {"A(1)"})), b);         // it ends or not by what is left on the stack
    CB_CHECK(unset && unset->err == Win32Lane::kLeftOut);
    // the rebuild calls into nothing: so does the original, with more steps, or it does not
    const std::string_view wild = cb::verify::compare::kExitWildCall;
    Fingerprint nowhere;
    nowhere.err = "call-into-nothing";
    const auto both = ended(original(nowhere, nowhere), run(wild, 19000, 0, {"A(1)"}));
    CB_CHECK(both && both->err == nowhere.err);
    CB_CHECK(differs(ended(original(end, end), run(wild, 19000, 0, {"A(1)"}))));
    CB_CHECK(!ended(original(nowhere, nowhere), run(wild, 19000, 0, {"B(1)"})));
    runs = 0;
    CB_CHECK(!ended(original(a, a), run(cut, 500000, 5, {"A(1)"})) && !ended(original(a, a), run(returned, 100, 5, {"B(1)"})));   // no such case: nothing is run
    CB_CHECK_EQ(runs, 0);
});

// An original that asks what nobody put on the stack: the input says nothing about the rebuild, and where all of them are so, the function is not judged.
CB_TEST("verify.win32.an_input_on_which_the_original_follows_the_stack_is_left_out", [] {
    using cb::formats::pe::Image;
    cb::emulate::pcode::LifterSet lifters(cb::emulate::pcode::PcodeConfig::from_environment(cb::fs::executable_path().parent_path(), cb::testing::data_path("decompile/engine/languages")));
    if (lifters.get(cb::emulate::pcode::Mode::X86Flat32) == nullptr) throw cb::testing::Skipped("no x86 lifter");
    const cb::fs::ScopedTempDir dir("cb_win32_follows");
    const std::filesystem::path module = cb::testing::data_path("formats/testdata/lz32.dll");
    const Image image = Image::open(module);
    const std::vector<std::uint32_t> functions = Win32Lane::functions(module);
    std::uint32_t at = 0, slot = 0;
    for (std::size_t i = 0; i + 1 < functions.size() && at == 0; ++i)
        if (functions[i + 1] - functions[i] >= 0x20) at = functions[i];
    const auto carve = cb::formats::pe_functions::PeCarve::open(module);
    for (const auto& import : carve.imports())
        if (import.second.name == "GlobalFree") slot = import.first;
    CB_CHECK(at != 0 && slot != 0);
    if (at == 0 || slot == 0) return;
    const auto with = [&](const char* name, bool asks, bool calls, bool asks_argument = false) {
        cb::Bytes body;
        if (asks) body.insert(body.end(), {0x83, 0x7C, 0x24, 0xE0, 0x00, 0x75, 0x08});            // cmp dword [esp-32], 0; jne end
        if (asks_argument) body.insert(body.end(), {0x83, 0x7C, 0x24, 0x04, 0x00, 0x75, 0x08});   // cmp dword [esp+4], 0; jne end
        if (calls) body.insert(body.end(), {0x6A, 0x07, 0xFF, 0x15, std::uint8_t(slot), std::uint8_t(slot >> 8), std::uint8_t(slot >> 16), std::uint8_t(slot >> 24)});   // push 7; call [GlobalFree]
        body.insert(body.end(), {0x33, 0xC0, 0xC3});                                              // end: xor eax, eax; ret
        cb::Bytes bytes(image.data().begin(), image.data().end());
        const auto rva = static_cast<std::uint32_t>(at - image.header().image_base);
        for (const cb::formats::pe::Section& s : image.sections())
            if (rva >= s.virtual_address && rva < s.virtual_address + s.raw_size) std::ranges::copy(body, bytes.begin() + (s.raw_ptr + (rva - s.virtual_address)));
        cb::fs::write_file(dir.path() / name, bytes);
        return dir.path() / name;
    };
    Win32Lane::Services services{.lifters = &lifters};
    services.tracer.resolve = [](std::string_view name) { return std::filesystem::path(std::string(name)); };
    services.import_argc = [](std::string_view, std::string_view) -> std::optional<std::int64_t> { return 1; };
    const auto judged = [&](const std::filesystem::path& original, const std::filesystem::path& rebuilt) {
        const Win32Lane::Context context(services, original);
        Win32Lane::Item item;
        item.key = std::format("{:x}", at), item.va = at, item.dll = rebuilt, item.entry = at;
        return Win32Lane::judge_function(context, item);
    };
    {   // a run's memory by place: mov ecx, [esp+4]; mov word [ecx], 0807h; ret
        cb::Bytes bytes(image.data().begin(), image.data().end());
        const cb::Bytes body = {0x8B, 0x4C, 0x24, 0x04, 0x66, 0xC7, 0x01, 0x07, 0x08, 0xC3};
        const auto rva = static_cast<std::uint32_t>(at - image.header().image_base);
        for (const cb::formats::pe::Section& s : image.sections())
            if (rva >= s.virtual_address && rva < s.virtual_address + s.raw_size) std::ranges::copy(body, bytes.begin() + (s.raw_ptr + (rva - s.virtual_address)));
        cb::fs::write_file(dir.path() / "writes.dll", bytes);
        const Win32Lane::Context context(services, dir.path() / "writes.dll");
        Vector v = Win32Lane::vectors().at(1);   // (pointers)
        const auto to = static_cast<std::uint64_t>(v.args.at(0));
        v.places = true;
        const auto run = cb::verify::lanes::win32::fingerprint(context, dir.path() / "writes.dll", at, v);
        CB_CHECK(!run.err && run.writes == std::format("{:x}=07 {:x}=08", to, to + 1));
    }
    {   // what was on the stack goes into memory: mov eax, [esp-32]; mov ecx, [esp+4]; mov [ecx], eax; xor eax, eax; ret. A rebuild has something else there
        const auto stores = [&](const char* name, bool own, std::uint8_t place) {
            cb::Bytes body;
            if (own) body.insert(body.end(), {0xB8, 0x05, 0x06, 0x07, 0x08});   // (mov eax, 08070605h)
            else body.insert(body.end(), {0x8B, 0x44, 0x24, 0xE0});
            body.insert(body.end(), {0x8B, 0x4C, 0x24, 0x04, 0x89, 0x41, place, 0x33, 0xC0, 0xC3});
            cb::Bytes bytes(image.data().begin(), image.data().end());
            const auto rva = static_cast<std::uint32_t>(at - image.header().image_base);
            for (const cb::formats::pe::Section& s : image.sections())
                if (rva >= s.virtual_address && rva < s.virtual_address + s.raw_size) std::ranges::copy(body, bytes.begin() + (s.raw_ptr + (rva - s.virtual_address)));
            cb::fs::write_file(dir.path() / name, bytes);
            return dir.path() / name;
        };
        const auto original = stores("leaves.dll", false, 0);
        const cb::store::Judgement left = judged(original, stores("leaves2.dll", true, 0));
        CB_CHECK(left.verdict != cb::store::Verdict::Divergent);
        CB_CHECK(std::ranges::any_of(left.limits, [](const std::string& s) { return s.starts_with(std::string(Win32Lane::kLeftOutInputs) + "="); }));
        CB_CHECK(judged(original, stores("beside.dll", true, 8)).verdict == cb::store::Verdict::Divergent);   // another place than the original's
    }
    const auto silent = with("silent.dll", false, false);
    const cb::store::Judgement left_out = judged(with("asks.dll", true, true), silent);
    CB_CHECK(left_out.verdict == cb::store::Verdict::Inconclusive);
    CB_CHECK(std::ranges::any_of(left_out.limits, [](const std::string& s) { return s.starts_with(std::string(Win32Lane::kLeftOutInputs) + "="); }));
    CB_CHECK(judged(with("calls.dll", false, true), silent).verdict == cb::store::Verdict::Divergent);                       // it calls whatever the stack holds
    CB_CHECK(judged(with("argument.dll", false, true, true), silent).verdict == cb::store::Verdict::Divergent);              // ... or by its argument
});

// What lies in a record of the function's own frame when its address is handed on, to an import or to a function of the module that shows nothing of it.
CB_TEST("verify.win32.a_record_handed_on_is_compared_by_what_the_function_wrote", [] {
    using cb::formats::pe::Image;
    cb::emulate::pcode::LifterSet lifters(cb::emulate::pcode::PcodeConfig::from_environment(cb::fs::executable_path().parent_path(), cb::testing::data_path("decompile/engine/languages")));
    if (lifters.get(cb::emulate::pcode::Mode::X86Flat32) == nullptr) throw cb::testing::Skipped("no x86 lifter");
    const cb::fs::ScopedTempDir dir("cb_win32_records");
    const std::filesystem::path module = cb::testing::data_path("formats/testdata/lz32.dll");
    const Image image = Image::open(module);
    const std::vector<std::uint32_t> functions = Win32Lane::functions(module);
    std::uint32_t at = 0, callee = 0, slot = 0;
    for (std::size_t i = 0; i + 1 < functions.size() && callee == 0; ++i)
        if (functions[i + 1] - functions[i] >= 0x40) (at == 0 ? at : callee) = functions[i];
    const auto carve = cb::formats::pe_functions::PeCarve::open(module);
    for (const auto& import : carve.imports())
        if (import.second.name == "GlobalFree") slot = import.first;
    CB_CHECK(at != 0 && callee != 0 && slot != 0);
    if (at == 0 || callee == 0 || slot == 0) return;
    int made = 0;
    // int record[2]; record[0] = argument; `second`; callee(record); `after`; return 0;
    const auto built = [&](cb::Bytes body, bool import, const cb::Bytes& after, const cb::Bytes& leave) {
        const auto number = [&](std::uint32_t v) { for (int k = 0; k < 4; ++k) body.push_back(static_cast<std::uint8_t>(v >> (8 * k))); };
        if (import) {
            body.insert(body.end(), {0xFF, 0x15});
            number(slot);
        } else {
            body.push_back(0xE8);
            number(callee - (at + static_cast<std::uint32_t>(body.size()) + 4));
        }
        body.insert(body.end(), after.begin(), after.end());
        body.insert(body.end(), leave.begin(), leave.end());
        cb::Bytes bytes(image.data().begin(), image.data().end());
        const auto put = [&](std::uint32_t where, const cb::Bytes& code) {
            const auto rva = static_cast<std::uint32_t>(where - image.header().image_base);
            for (const cb::formats::pe::Section& s : image.sections())
                if (rva >= s.virtual_address && rva < s.virtual_address + s.raw_size) std::ranges::copy(code, bytes.begin() + (s.raw_ptr + (rva - s.virtual_address)));
        };
        put(at, body);
        put(callee, {0x33, 0xC0, 0xC2, 0x04, 0x00});                                                 // xor eax, eax; ret 4
        const std::filesystem::path out = dir.path() / std::format("record{}.dll", made++);
        cb::fs::write_file(out, bytes);
        return out;
    };
    const auto with = [&](const cb::Bytes& second, bool import, const cb::Bytes& after = {}) {
        cb::Bytes body = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10, 0x8B, 0x45, 0x08, 0x89, 0x45, 0xF8};   // push ebp; mov ebp, esp; sub esp, 16; mov eax, [ebp+8]; mov [ebp-8], eax
        body.insert(body.end(), second.begin(), second.end());
        body.insert(body.end(), {0x8D, 0x45, 0xF8, 0x50});                                           // lea eax, [ebp-8]; push eax
        return built(std::move(body), import, after, {0x33, 0xC0, 0xC9, 0xC3});                      // xor eax, eax; leave; ret
    };
    // the same without a frame pointer
    const auto without = [&](std::uint8_t second, bool import) {
        return built({0x83, 0xEC, 0x14, 0x8B, 0x44, 0x24, 0x18, 0x89, 0x44, 0x24, 0x08,              // sub esp, 20; mov eax, [esp+24]; mov [esp+8], eax
                      0xC7, 0x44, 0x24, 0x0C, second, 0, 0, 0, 0x8D, 0x44, 0x24, 0x08, 0x50},        // mov dword [esp+12], second; lea eax, [esp+8]; push eax
                     import, {}, {0x33, 0xC0, 0x83, 0xC4, 0x14, 0xC3});                              // xor eax, eax; add esp, 20; ret
    };
    Win32Lane::Services services{.lifters = &lifters};
    services.tracer.resolve = [](std::string_view name) { return std::filesystem::path(std::string(name)); };
    services.import_argc = [](std::string_view, std::string_view) -> std::optional<std::int64_t> { return 1; };
    const auto judged = [&](const std::filesystem::path& original, const std::filesystem::path& rebuilt) {
        const Win32Lane::Context context(services, original);
        Win32Lane::Item item;
        item.key = std::format("{:x}", at), item.va = at, item.dll = rebuilt, item.entry = at;
        return Win32Lane::judge_function(context, item);
    };
    const auto stores = [](std::uint8_t value) { return cb::Bytes{0xC7, 0x45, 0xFC, value, 0, 0, 0}; };   // mov dword [ebp-4], value
    for (const bool import : {true, false}) {
        const auto seven = with(stores(7), import);
        CB_CHECK(judged(seven, with(stores(7), import)).verdict == cb::store::Verdict::Equivalent);
        const cb::store::Judgement other = judged(seven, with(stores(8), import));
        CB_CHECK(other.verdict == cb::store::Verdict::Divergent);
        CB_CHECK_EQ(other.reason, std::string("record-differs"));
        CB_CHECK(judged(seven, with({}, import)).verdict == cb::store::Verdict::Divergent);               // it stores nothing there
        // a variable of its own behind the record, which it reads again: another compiler has another one there
        const cb::Bytes read = {0x8B, 0x4D, 0xFC};                                                        // mov ecx, [ebp-4]
        CB_CHECK(judged(with(stores(7), import, read), with(stores(8), import, read)).verdict == cb::store::Verdict::Equivalent);
        CB_CHECK(judged(seven, with(stores(8), import, read)).verdict == cb::store::Verdict::Equivalent);
        // what is stored at the address itself is the record's, read again or not
        const auto first = [](std::uint8_t value) { return cb::Bytes{0xC7, 0x45, 0xF8, value, 0, 0, 0}; };   // mov dword [ebp-8], value
        const cb::Bytes read_first = {0x8B, 0x4D, 0xF8};                                                  // mov ecx, [ebp-8]
        CB_CHECK(judged(with(first(7), import, read_first), with(first(8), import, read_first)).verdict == cb::store::Verdict::Divergent);
        // a read by ESP that no input comes to: which place it reads is not known, so the second number may be a variable
        const cb::Bytes never = {0xEB, 0x04, 0x8B, 0x4C, 0x24, 0x0C};                                     // jmp over; mov ecx, [esp+12]; over:
        CB_CHECK(judged(with(stores(7), import, never), with(stores(8), import, never)).verdict == cb::store::Verdict::Equivalent);
        CB_CHECK(judged(with(first(7), import, never), with(first(8), import, never)).verdict == cb::store::Verdict::Divergent);
        // a number put together in place
        const auto flags = [](std::uint8_t value) { return cb::Bytes{0xC7, 0x45, 0xFC, 0, 0, 0, 0, 0x83, 0x4D, 0xFC, value}; };   // mov dword [ebp-4], 0; or dword [ebp-4], value
        CB_CHECK(judged(with(flags(1), import), with(flags(2), import)).verdict == cb::store::Verdict::Divergent);
        // what lies behind the record is a register of the caller's, which the original keeps there and the rebuild does not
        CB_CHECK(judged(seven, without(7, import)).verdict == cb::store::Verdict::Equivalent);
        CB_CHECK(judged(seven, without(8, import)).verdict == cb::store::Verdict::Divergent);
        // an address of the frame is one, wherever it is
        CB_CHECK(judged(with({0x89, 0x6D, 0xFC}, import), with({0x89, 0x65, 0xFC}, import)).verdict == cb::store::Verdict::Equivalent);   // mov [ebp-4], ebp; mov [ebp-4], esp
        // what lay there, stored again beside two bytes of its own, is nothing it wrote; zeros are
        const auto two = with({0x66, 0xC7, 0x45, 0xFC, 7, 0}, import);                                    // mov word [ebp-4], 7
        CB_CHECK(judged(two, with({0x81, 0x65, 0xFC, 0, 0, 0xFF, 0xFF, 0x83, 0x4D, 0xFC, 7}, import)).verdict == cb::store::Verdict::Equivalent);   // and dword [ebp-4], FFFF0000h; or dword [ebp-4], 7
        CB_CHECK(judged(two, seven).verdict == cb::store::Verdict::Divergent);
        // what nothing gave the original
        CB_CHECK(judged(with({0x8B, 0x4C, 0x24, 0xE0, 0x89, 0x4D, 0xFC}, import), seven).verdict == cb::store::Verdict::Equivalent);      // mov ecx, [esp-32]; mov [ebp-4], ecx
    }
});

// An address of the stack is somewhere else in each build: as the result, and with an import's answer added to it (SHLWAPI's StrFromTimeIntervalA copies to the end
// of the text that LoadStringA put in a local).
CB_TEST("verify.win32.a_stack_address_is_one_as_the_result_and_with_an_answer_added", [] {
    using cb::formats::pe::Image;
    cb::emulate::pcode::LifterSet lifters(cb::emulate::pcode::PcodeConfig::from_environment(cb::fs::executable_path().parent_path(), cb::testing::data_path("decompile/engine/languages")));
    if (lifters.get(cb::emulate::pcode::Mode::X86Flat32) == nullptr) throw cb::testing::Skipped("no x86 lifter");
    const cb::fs::ScopedTempDir dir("cb_win32_stack");
    const std::filesystem::path module = cb::testing::data_path("formats/testdata/lz32.dll");
    const Image image = Image::open(module);
    const std::vector<std::uint32_t> functions = Win32Lane::functions(module);
    std::uint32_t at = 0, slot = 0;
    for (std::size_t i = 0; i + 1 < functions.size() && at == 0; ++i)
        if (functions[i + 1] - functions[i] >= 0x40) at = functions[i];
    const auto carve = cb::formats::pe_functions::PeCarve::open(module);
    for (const auto& import : carve.imports())
        if (import.second.name == "GlobalFree") slot = import.first;
    CB_CHECK(at != 0 && slot != 0);
    if (at == 0 || slot == 0) return;
    int made = 0;
    const auto built = [&](const cb::Bytes& body) {
        cb::Bytes bytes(image.data().begin(), image.data().end());
        const auto rva = static_cast<std::uint32_t>(at - image.header().image_base);
        for (const cb::formats::pe::Section& s : image.sections())
            if (rva >= s.virtual_address && rva < s.virtual_address + s.raw_size) std::ranges::copy(body, bytes.begin() + (s.raw_ptr + (rva - s.virtual_address)));
        const std::filesystem::path out = dir.path() / std::format("stack{}.dll", made++);
        cb::fs::write_file(out, bytes);
        return out;
    };
    // push ebp; mov ebp, esp; sub esp, 16; push 0; call [slot]; `lea`; push ecx; call [slot]; xor eax, eax; leave; ret
    const auto adds = [&](const cb::Bytes& lea) {
        cb::Bytes body = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10, 0x6A, 0x00};
        const auto call = [&] {
            body.insert(body.end(), {0xFF, 0x15});
            for (int k = 0; k < 4; ++k) body.push_back(static_cast<std::uint8_t>(slot >> (8 * k)));
        };
        call();
        body.insert(body.end(), lea.begin(), lea.end());
        body.push_back(0x51);
        call();
        body.insert(body.end(), {0x33, 0xC0, 0xC9, 0xC3});
        return built(body);
    };
    Win32Lane::Services services{.lifters = &lifters};
    services.tracer.resolve = [](std::string_view name) { return std::filesystem::path(std::string(name)); };
    services.import_argc = [](std::string_view, std::string_view) -> std::optional<std::int64_t> { return 1; };
    const auto judged = [&](const std::filesystem::path& original, const std::filesystem::path& rebuilt) {
        const Win32Lane::Context context(services, original);
        Win32Lane::Item item;
        item.key = std::format("{:x}", at), item.va = at, item.dll = rebuilt, item.entry = at;
        return Win32Lane::judge_function(context, item).verdict;
    };
    const auto behind = adds({0x8D, 0x4C, 0x05, 0xF8});                                                       // lea ecx, [ebp+eax-8]
    CB_CHECK(judged(behind, adds({0x8D, 0x4C, 0x05, 0xF4})) == cb::store::Verdict::Equivalent);               // [ebp+eax-12]
    CB_CHECK(judged(behind, adds({0x8D, 0x4D, 0xF8})) == cb::store::Verdict::Divergent);                      // [ebp-8]: nothing added
    CB_CHECK(judged(adds({0x8D, 0x48, 0x08}), adds({0x8D, 0x48, 0x0C})) == cb::store::Verdict::Divergent);    // [eax+8], [eax+12]: no address of the stack
    const auto gives = built({0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10, 0x8D, 0x45, 0xF8, 0xC9, 0xC3});             // ...; lea eax, [ebp-8]; leave; ret
    CB_CHECK(judged(gives, built({0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10, 0x8D, 0x45, 0xF4, 0xC9, 0xC3})) == cb::store::Verdict::Equivalent);
    CB_CHECK(judged(gives, built({0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10, 0x33, 0xC0, 0x90, 0xC9, 0xC3})) == cb::store::Verdict::Divergent);   // xor eax, eax
});

// Only what the original does otherwise at the same place as the rebuild, or before it, says that the rebuild is not to blame.
CB_TEST("verify.win32.a_rebuild_that_is_different_sooner_than_the_original_is_wrong", [] {
    using cb::verify::compare::Difference;
    using cb::verify::compare::Fingerprint;
    using Calls = std::vector<std::string>;
    const auto run = [](std::string_view exit, Calls calls, std::int64_t ret = 0) {
        Fingerprint f;
        f.exit = exit, f.ret = ret, f.steps = 100, f.deps = std::move(calls);
        return f;
    };
    const std::string_view returned = cb::verify::compare::kExitReturned, fault = "fault";
    const Fingerprint a = run(returned, {"A(1)", "B(2)", "C(3)"});
    const auto excused = [&](const Fingerprint& own, const Fingerprint& b) {
        const Difference d = cb::verify::compare::first_difference(a, b);
        CB_CHECK(d != Difference::None);
        return Win32Lane::follows_leftovers([&](const Vector& v) { return v.sentinels ? own : a; }, Vector{}, a, b, d);
    };
    const Fingerprint at_second = run(returned, {"A(1)", "B(9)", "C(3)"}), at_third = run(returned, {"A(1)", "B(2)", "C(9)"});
    CB_CHECK(excused(at_second, at_third));                                             // the original is different before
    CB_CHECK(excused(at_second, run(returned, {"A(1)", "B(7)", "C(3)"})));              // ... at the same call, in the same argument
    CB_CHECK(!excused(at_second, run(returned, {"A(1)", "X()", "C(3)"})));              // the original calls B both times
    CB_CHECK(excused(run(returned, {"A(1)", "Y(4)"}), run(returned, {"A(1)", "X()", "C(3)"})));   // it calls something else itself
    const Fingerprint two = run(returned, {"D(1,2)"}), second = run(returned, {"D(1,8)"});
    const auto excused_of_two = [&](const Fingerprint& b) {
        return Win32Lane::follows_leftovers([&](const Vector& v) { return v.sentinels ? second : two; }, Vector{}, two, b, Difference::Deps);
    };
    CB_CHECK(excused_of_two(run(returned, {"D(1,9)"})));
    CB_CHECK(!excused_of_two(run(returned, {"D(5,9)"})));                               // the first argument is no leftover
    CB_CHECK(!excused_of_two(run(returned, {"D(5,2)"})));
    CB_CHECK(!excused(at_third, at_second));                                            // ... after: the rebuild's own fault
    CB_CHECK(!excused(a, at_second));                                                   // ... nowhere
    CB_CHECK(!excused(run(fault, {"A(1)", "B(2)", "C(3)"}), at_third));                  // it ends otherwise, after the call that is different
    CB_CHECK(excused(at_third, run(fault, {"A(1)", "B(2)", "C(3)"})));                   // the rebuild ends otherwise, after the original's other call
    CB_CHECK(!excused(at_third, run(fault, {"A(1)", "B(2)"})));                         // (before the call that the original makes both times)
    CB_CHECK(excused(run(fault, {"A(1)", "B(2)"}), run(fault, {"A(1)", "B(2)"})));      // (the original does not always come to it either)
    CB_CHECK(!excused(at_third, run(fault, {"A(1)"})));                                 // (before it)
    CB_CHECK(!excused(run(returned, {"A(1)", "B(2)", "C(3)"}, 5), at_third));            // another result says nothing about a call
    Fingerprint broken = at_second;
    broken.err = "no observation";
    CB_CHECK(!excused(broken, at_third));
});

// Each excuse reaches as far as the original's own difference does, and no further.
CB_TEST("verify.win32.only_what_the_original_does_otherwise_itself_is_excused", [] {
    using cb::verify::compare::Difference;
    using cb::verify::compare::Fingerprint;
    Fingerprint a;
    a.exit = cb::verify::compare::kExitReturned, a.ret = 0x11223344, a.steps = 100, a.pop = 8, a.saved = true, a.writes = "1:old";
    const auto changed = [&](const std::function<void(Fingerprint&)>& change) {
        Fingerprint f = a;
        change(f);
        return f;
    };
    const auto excused = [&](const Fingerprint& own, const Fingerprint& b) {
        const Difference d = cb::verify::compare::first_difference(a, b);
        CB_CHECK(d != Difference::None);
        return Win32Lane::follows_leftovers([&](const Vector& v) { return v.sentinels ? own : a; }, Vector{}, a, b, d);
    };
    // the result, byte by byte
    const Fingerprint upper = changed([](Fingerprint& f) { f.ret = 0x55663344; });
    CB_CHECK(excused(upper, changed([](Fingerprint& f) { f.ret = 0x77883344; })));
    CB_CHECK(!excused(upper, changed([](Fingerprint& f) { f.ret = 0x77883345; })));     // the low byte is no leftover
    CB_CHECK(!excused(upper, changed([](Fingerprint& f) { f.ret = 0x11223345; })));
    CB_CHECK(!excused(changed([](Fingerprint& f) { f.deps = {"A(1)"}; }), changed([](Fingerprint& f) { f.ret = 5; })));   // another call says nothing about the same result
    // the stack's move and the saved registers, each by itself
    const Fingerprint moved = changed([](Fingerprint& f) { f.pop = 4; }), spoilt = changed([](Fingerprint& f) { f.saved = false; });
    CB_CHECK(!excused(upper, moved));
    CB_CHECK(!excused(upper, spoilt));
    CB_CHECK(excused(changed([](Fingerprint& f) { f.pop = 12; }), moved));
    CB_CHECK(excused(spoilt, spoilt));
    // memory, place by place
    const auto memory = [&](std::string_view now, std::string_view own, std::string_view built) {
        const auto original = [&](const Vector& v) {
            return changed([&](Fingerprint& f) { f.writes = v.places ? std::string(v.sentinels ? own : now) : v.sentinels && own != now ? "1:own" : "1:old"; });
        };
        const auto rebuilt = [&](const Vector& v) { return changed([&](Fingerprint& f) { f.writes = v.places ? std::string(built) : "1:new"; }); };
        return Win32Lane::follows_leftovers(original, Vector{}, a, rebuilt(Vector{}), Difference::Writes, rebuilt);
    };
    CB_CHECK(memory("10=01 11=02", "10=01 11=a5", "10=01 11=07"));
    CB_CHECK(memory("10=01 11=02", "10=01 11=a5", "10=01"));
    CB_CHECK(!memory("10=01 11=02", "10=01 11=a5", "10=03 11=07"));
    CB_CHECK(!memory("10=01 11=02", "10=01 11=a5", "10=01 11=02 12=03"));
    CB_CHECK(!memory("10=01", "10=01", "10=02"));
    CB_CHECK(!excused(upper, changed([](Fingerprint& f) { f.writes = "1:new"; })));     // a leftover in the result says nothing about memory
});

// An original that does not end with all the room either: the calls it made by then are the rebuild's to make.
CB_TEST("verify.win32.the_calls_of_an_original_that_never_ends_are_compared", [] {
    using cb::verify::compare::Fingerprint;
    Fingerprint a;
    a.exit = cb::verify::compare::kExitTruncated, a.truncated = true, a.steps = cb::emulate::emulator::kMaxInsns, a.deps = {"A(1)"};
    Fingerprint on = a;
    on.steps = Win32Lane::kRoom, on.deps = {"A(1)", "B(2)"};
    const auto original = [&](const Vector& v) { return v.room ? on : a; };
    const auto ended = [&](std::vector<std::string> calls) {
        Fingerprint b;
        b.exit = cb::verify::compare::kExitReturned, b.ret = 0, b.steps = cb::emulate::emulator::kMaxInsns + 1, b.deps = std::move(calls);
        return Win32Lane::ended_past_the_limit(original, Vector{}, a, b);
    };
    const auto all = ended({"A(1)", "B(2)"}), missing = ended({"A(1)"}), other = ended({"A(1)", "B(3)"});
    CB_CHECK(all && all->err == Win32Lane::kNoEnd);
    CB_CHECK(missing && !missing->err && cb::verify::compare::first_difference(a, *missing) != cb::verify::compare::Difference::None);
    CB_CHECK(other && !other->err && cb::verify::compare::first_difference(a, *other) != cb::verify::compare::Difference::None);
});

// Only the arguments that are marked are the original's leftovers, and only where it calls the same.
CB_TEST("verify.win32.an_argument_beside_a_leftover_one_is_compared", [] {
    using cb::verify::compare::Fingerprint;
    const auto run = [](std::string call) {
        Fingerprint f;
        f.exit = cb::verify::compare::kExitReturned, f.ret = 0, f.deps = {std::move(call)};
        return f;
    };
    const std::string mark = std::format("{0:x}{0:x}{0:x}{0:x}", cb::emulate::emulator::kLeftoverByte);
    const Fingerprint a = run("A(1,2)");
    const auto given = [&](const std::string& marked, const std::string& b) {
        return Win32Lane::without_leftover_arguments([&](const Vector& v) { return v.marked ? run(marked) : a; }, Vector{}, a, run(b)).has_value();
    };
    CB_CHECK(given("A(1," + mark + ")", "A(1,9)"));
    CB_CHECK(!given("A(1," + mark + ")", "A(7,9)"));
    CB_CHECK(!given("A(1,2)", "A(1,9)"));
    CB_CHECK(!given("X(1," + mark + ")", "A(1,9)"));
});

// Through the judge: a loop of the original's that takes a little more than the limit.
CB_TEST("verify.win32.a_loop_just_past_the_limit_is_judged_by_its_end", [] {
    using cb::formats::pe::Image;
    cb::emulate::pcode::LifterSet lifters(cb::emulate::pcode::PcodeConfig::from_environment(cb::fs::executable_path().parent_path(), cb::testing::data_path("decompile/engine/languages")));
    if (lifters.get(cb::emulate::pcode::Mode::X86Flat32) == nullptr) throw cb::testing::Skipped("no x86 lifter");
    const cb::fs::ScopedTempDir dir("cb_win32_limit");
    const std::filesystem::path module = cb::testing::data_path("formats/testdata/lz32.dll");
    const Image image = Image::open(module);
    const std::vector<std::uint32_t> functions = Win32Lane::functions(module);
    std::uint32_t at = 0;
    for (std::size_t i = 0; i + 1 < functions.size() && at == 0; ++i)
        if (functions[i + 1] - functions[i] >= 0x20) at = functions[i];
    CB_CHECK(at != 0);
    if (at == 0) return;
    const auto with = [&](const char* name, std::uint32_t passes, std::uint8_t value) {   // mov ecx, passes; again: dec ecx; jnz again; mov eax, value; ret
        const cb::Bytes body = {0xB9, std::uint8_t(passes), std::uint8_t(passes >> 8), std::uint8_t(passes >> 16), 0, 0x49, 0x75, 0xFD, 0xB8, value, 0, 0, 0, 0xC3};
        cb::Bytes bytes(image.data().begin(), image.data().end());
        const auto rva = static_cast<std::uint32_t>(at - image.header().image_base);
        for (const cb::formats::pe::Section& s : image.sections())
            if (rva >= s.virtual_address && rva < s.virtual_address + s.raw_size) std::ranges::copy(body, bytes.begin() + (s.raw_ptr + (rva - s.virtual_address)));
        cb::fs::write_file(dir.path() / name, bytes);
        return dir.path() / name;
    };
    Win32Lane::Services services{.lifters = &lifters};
    services.tracer.resolve = [](std::string_view name) { return std::filesystem::path(std::string(name)); };
    constexpr std::uint32_t kPasses = static_cast<std::uint32_t>(emu::kMaxInsns) / 2;
    const Win32Lane::Context context(services, with("original.dll", kPasses + 200, 5));
    const auto judged = [&](const char* name, std::uint32_t passes, std::uint8_t value) {
        Win32Lane::Item item;
        item.key = std::format("{:x}", at), item.va = at, item.dll = with(name, passes, value), item.entry = at;
        return Win32Lane::judge_function(context, item).verdict;
    };
    CB_CHECK(judged("shorter.dll", kPasses - 200, 5) != cb::store::Verdict::Divergent);
    CB_CHECK(judged("other.dll", kPasses - 200, 6) == cb::store::Verdict::Divergent);
});

// Through the judge: runs that end at a limit of the emulator's, calls that come after it, and what a function finds of its own earlier calls.
CB_TEST("verify.win32.what_the_check_itself_brings_about_is_no_difference", [] {
    using cb::formats::pe::Image;
    cb::emulate::pcode::LifterSet lifters(cb::emulate::pcode::PcodeConfig::from_environment(cb::fs::executable_path().parent_path(), cb::testing::data_path("decompile/engine/languages")));
    if (lifters.get(cb::emulate::pcode::Mode::X86Flat32) == nullptr) throw cb::testing::Skipped("no x86 lifter");
    const cb::fs::ScopedTempDir dir("cb_win32_itself");
    const std::filesystem::path module = cb::testing::data_path("formats/testdata/lz32.dll");
    const Image image = Image::open(module);
    const std::vector<std::uint32_t> functions = Win32Lane::functions(module);
    std::uint32_t at = 0, callee = 0, slot = 0;
    for (std::size_t i = 0; i + 1 < functions.size() && callee == 0; ++i)   // (the one at the start of the code is tried by itself, below)
        if (functions[i] - functions[0] >= 0x40 && functions[i + 1] - functions[i] >= 0x40) (at == 0 ? at : callee) = functions[i];
    const auto carve = cb::formats::pe_functions::PeCarve::open(module);
    for (const auto& import : carve.imports())
        if (import.second.name == "GlobalFree") slot = import.first;
    CB_CHECK(at != 0 && callee != 0 && slot != 0);
    if (at == 0 || callee == 0 || slot == 0) return;
    int made = 0;
    std::uint32_t entry = at;
    const auto with = [&](const cb::Bytes& body, const cb::Bytes& called = {}) {
        cb::Bytes bytes(image.data().begin(), image.data().end());
        const auto put = [&](std::uint32_t where, const cb::Bytes& code) {
            const auto rva = static_cast<std::uint32_t>(where - image.header().image_base);
            for (const cb::formats::pe::Section& s : image.sections())
                if (rva >= s.virtual_address && rva < s.virtual_address + s.raw_size) std::ranges::copy(code, bytes.begin() + (s.raw_ptr + (rva - s.virtual_address)));
        };
        put(entry, body);
        put(callee, called);
        const std::filesystem::path out = dir.path() / std::format("itself{}.dll", made++);
        cb::fs::write_file(out, bytes);
        return out;
    };
    Win32Lane::Services services{.lifters = &lifters};
    services.tracer.resolve = [](std::string_view name) { return std::filesystem::path(std::string(name)); };
    services.import_argc = [](std::string_view, std::string_view) -> std::optional<std::int64_t> { return 1; };
    const auto judged = [&](const std::filesystem::path& original, const std::filesystem::path& rebuilt) {
        const Win32Lane::Context context(services, original);
        Win32Lane::Item item;
        item.key = std::format("{:x}", entry), item.va = entry, item.dll = rebuilt, item.entry = entry;
        return Win32Lane::judge_function(context, item).verdict;
    };
    // a byte in each page, without end: the one that looked at a page more gets to one less
    const cb::Bytes pages = {0xB9, 0, 0, 0, 0x10, 0xC6, 0x01, 0x01, 0x81, 0xC1, 0, 0x10, 0, 0, 0xEB, 0xF5};   // mov ecx, 10000000h; again: mov byte [ecx], 1; add ecx, 1000h; jmp again
    cb::Bytes more = {0xA0, 0, 0, 0, 0x40};                                                                     // mov al, [40000000h]
    more.insert(more.end(), pages.begin(), pages.end());
    CB_CHECK(judged(with(pages), with(more)) != cb::store::Verdict::Divergent);
    // a loop that takes the original past the limit unless the second field of the object is 0, and then a call through the object's table
    const auto late = [&](std::uint32_t passes, const cb::Bytes& give) {
        cb::Bytes body = {0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08, 0xB9, 1, 0, 0, 0, 0x83, 0x78, 0x04, 0x00, 0x74, 0x05};                  // push ebp; mov ebp, esp; mov eax, [ebp+8]; mov ecx, 1; cmp dword [eax+4], 0; je again
        body.insert(body.end(), {0xB9, std::uint8_t(passes), std::uint8_t(passes >> 8), 0, 0, 0x49, 0x75, 0xFD});                     // mov ecx, passes; again: dec ecx; jnz again
        body.insert(body.end(), give.begin(), give.end());
        body.insert(body.end(), {0x8B, 0x45, 0x08, 0x8B, 0x00, 0xFF, 0x10, 0x33, 0xC0, 0xC9, 0xC3});            // mov eax, [ebp+8]; mov eax, [eax]; call [eax]; xor eax, eax; leave; ret
        return with(body);
    };
    constexpr std::uint32_t kPasses = static_cast<std::uint32_t>(emu::kMaxInsns) / 2;
    const auto stored = [](std::uint8_t value) { return cb::Bytes{0xC7, 0x44, 0x24, 0xFC, value, 0, 0, 0, 0x83, 0xEC, 0x04}; };   // mov dword [esp-4], value; sub esp, 4
    for (const std::uint32_t where : {functions[0], at}) {   // at the start of the code too, where nothing is before the call to count its arguments by
        entry = where;
        const auto seen = judged(late(kPasses + 200, {0x6A, 0x07}), late(kPasses - 200, stored(7)));                                  // push 7
        CB_CHECK(seen == cb::store::Verdict::Equivalent || seen == cb::store::Verdict::Consistent);
        CB_CHECK(judged(late(kPasses + 200, {0x6A, 0x07}), late(kPasses - 200, {0x6A, 0x08})) == cb::store::Verdict::Divergent);
        CB_CHECK(judged(late(100, {0x6A, 0x07}), late(100, {0x6A, 0x08})) == cb::store::Verdict::Divergent);   // (and where no limit is near)
        const auto both = judged(late(kPasses + 200, {0x6A, 0x07}), late(kPasses + 300, stored(7)));             // (the rebuild needs more steps too)
        CB_CHECK(both == cb::store::Verdict::Equivalent || both == cb::store::Verdict::Consistent);
        CB_CHECK(judged(late(kPasses + 200, {0x6A, 0x07}), late(kPasses + 300, {0x6A, 0x08})) == cb::store::Verdict::Divergent);
    }
    entry = at;
    // the address of the handler's record is kept in the thread's block, which no pointer that wraps round reads
    const auto handler = [&](std::uint16_t frame, const cb::Bytes& then) {
        cb::Bytes body = {0x55, 0x8B, 0xEC, 0x81, 0xEC, std::uint8_t(frame), std::uint8_t(frame >> 8), 0, 0, 0x64, 0x89, 0x25, 0, 0, 0, 0};   // push ebp; mov ebp, esp; sub esp, frame; mov fs:[0], esp
        body.insert(body.end(), then.begin(), then.end());
        body.insert(body.end(), {0x64, 0xC7, 0x05, 0, 0, 0, 0, 0, 0, 0, 0, 0x33, 0xC0, 0xC9, 0xC3});             // mov dword fs:[0], 0; xor eax, eax; leave; ret
        return with(body);
    };
    const cb::Bytes wrapped = {0xA1, 1, 0, 0, 0, 0xA3, 0, 0, 0x50, 0};                                          // mov eax, [1]; mov [500000h], eax
    const auto chained = [](std::uint8_t value) { return cb::Bytes{0x64, 0xA1, 0, 0, 0, 0, 0xC7, 0x05, 0, 0, 0x50, 0, value, 0, 0, 0}; };   // mov eax, fs:[0]; mov dword [500000h], value
    CB_CHECK(judged(handler(0x40, wrapped), handler(0x440, wrapped)) == cb::store::Verdict::Equivalent);
    CB_CHECK(judged(handler(0x40, chained(5)), handler(0x440, chained(5))) == cb::store::Verdict::Equivalent);
    CB_CHECK(judged(handler(0x40, chained(5)), handler(0x440, chained(6))) == cb::store::Verdict::Divergent);   // (through FS it is the chain itself)
    // the second call works with what the first left in its local
    const auto number = [](std::uint32_t v) { return cb::Bytes{std::uint8_t(v), std::uint8_t(v >> 8), std::uint8_t(v >> 16), std::uint8_t(v >> 24)}; };
    const auto twice = [&](std::uint8_t left, std::uint8_t added) {
        cb::Bytes body;
        for (const std::uint8_t second : {std::uint8_t{0}, std::uint8_t{1}}) {   // push second; call callee; pop ecx
            body.insert(body.end(), {0x6A, second, 0xE8});
            const cb::Bytes to = number(callee - (at + static_cast<std::uint32_t>(body.size()) + 4));
            body.insert(body.end(), to.begin(), to.end());
            body.push_back(0x59);
        }
        body.insert(body.end(), {0x33, 0xC0, 0xC3});
        cb::Bytes called = {0x83, 0xEC, 0x08, 0x83, 0x7C, 0x24, 0x0C, 0x00, 0x74, 0x0D, 0x8B, 0x04, 0x24, 0x83, 0xC0, added, 0x50, 0xFF, 0x15};   // sub esp, 8; cmp dword [esp+12], 0; je leave; mov eax, [esp]; add eax, added; push eax; call [GlobalFree]
        const cb::Bytes import = number(slot);
        called.insert(called.end(), import.begin(), import.end());
        called.insert(called.end(), {0xC7, 0x04, 0x24, left, 0, 0, 0, 0x83, 0xC4, 0x08, 0xC3});                 // leave: mov dword [esp], left; add esp, 8; ret
        return with(body, called);
    };
    CB_CHECK(judged(twice(7, 1), twice(9, 1)) == cb::store::Verdict::Inconclusive);
});

// What a register held above a byte is nothing to a function that takes a byte.
CB_TEST("verify.win32.an_argument_is_what_the_function_takes_of_it", [] {
    CB_CHECK_EQ(Win32Lane::taken("KERNEL32.ISDBCSLEADBYTE", 0, 0x20FF41), 0x41);
    CB_CHECK_EQ(Win32Lane::taken("KERNEL32.ISDBCSLEADBYTEEX", 0, 0x20FF41), 0x20FF41);
    CB_CHECK_EQ(Win32Lane::taken("KERNEL32.ISDBCSLEADBYTEEX", 1, 0x20FF41), 0x41);
    CB_CHECK_EQ(Win32Lane::taken("USER32.SETWINDOWWORD", 2, 0x20FF41), 0xFF41);
    CB_CHECK_EQ(Win32Lane::taken("USER32.SETWINDOWLONGA", 2, 0x20FF41), 0x20FF41);
});

// A flat thunk's arguments are what the function it ends in takes off; the next `ret` behind it is another function's.
CB_TEST("verify.win32.a_flat_thunk_takes_what_its_end_takes", [] {
    using cb::formats::pe::Image;
    const cb::fs::ScopedTempDir dir("cb_win32_thunks");
    const std::filesystem::path module = cb::testing::data_path("formats/testdata/lz32.dll");
    const Image image = Image::open(module);
    const std::vector<std::uint32_t> functions = Win32Lane::functions(module);
    std::uint32_t at = 0;
    for (std::size_t i = 0; i + 1 < functions.size() && at == 0; ++i)
        if (functions[i + 1] - functions[i] >= 0x20) at = functions[i];
    std::uint32_t slot = 0, other = 0;
    const auto carve = cb::formats::pe_functions::PeCarve::open(module);
    for (const auto& import : carve.imports()) {
        if (import.second.name == "GlobalFree") slot = import.first;
        else if (import.second.name[0] != '#') other = import.first;
    }
    CB_CHECK(at != 0 && slot != 0 && other != 0);
    if (at == 0 || slot == 0 || other == 0) return;
    cb::platforms::DecoderSet decoders;
    const cb::platforms::Decoder& decoder = decoders.get(cb::platforms::Arch::X86, 32, false);
    const auto count = [&](cb::Bytes body) -> std::optional<std::int64_t> {
        cb::Bytes bytes(image.data().begin(), image.data().end());
        constexpr std::string_view kWas = "GlobalFree", kIs{"FT_Exit20\0", 10};   // (the import of that slot, by another name)
        const auto name = std::ranges::search(bytes, kWas, {}, {}, [](char c) { return static_cast<std::uint8_t>(c); });
        CB_CHECK(!name.empty());
        std::ranges::copy(kIs, name.begin());
        const auto rva = static_cast<std::uint32_t>(at - image.header().image_base);
        for (const cb::formats::pe::Section& s : image.sections())
            if (rva >= s.virtual_address && rva < s.virtual_address + s.raw_size) std::ranges::copy(body, bytes.begin() + (s.raw_ptr + (rva - s.virtual_address)));
        cb::fs::write_file(dir.path() / "thunk.dll", bytes);
        return Win32Lane::thunk_arguments(cb::formats::pe_functions::PeCarve::open(dir.path() / "thunk.dll"), decoder, at);
    };
    const auto through = [](cb::Bytes first, std::uint32_t to, cb::Bytes last) {   // first; jmp [to]; last
        first.insert(first.end(), {0xFF, 0x25, std::uint8_t(to), std::uint8_t(to >> 8), std::uint8_t(to >> 16), std::uint8_t(to >> 24)});
        first.insert(first.end(), last.begin(), last.end());
        return first;
    };
    const std::optional<std::int64_t> none;
    CB_CHECK_EQ(count({0x33, 0xC0, 0xC2, 0x08, 0x00}).value_or(-1), 2);                                                  // xor eax, eax; ret 8
    CB_CHECK_EQ(count({0xC3}).value_or(-1), 0);
    CB_CHECK_EQ(count(through({0x33, 0xC0}, slot, {0xC2, 0x10, 0x00})).value_or(-1), 5);                                 // to FT_Exit20, and a `ret 10h` behind it
    CB_CHECK_EQ(count(through({0x33, 0xC0, 0xEB, 0x03, 0xC2, 0x10, 0x00}, slot, {0xC2, 0x10, 0x00})).value_or(-1), 5);   // by a stub of jumps (jmp over a `ret 10h`)
    CB_CHECK(count(through({0x33, 0xC0}, other, {0xC2, 0x10, 0x00})) == none);                                           // to an import that says nothing
    CB_CHECK(count({0xFF, 0xE0, 0xC2, 0x10, 0x00}) == none);                                                             // jmp eax
    CB_CHECK(count({0xEB, 0xFE, 0xC2, 0x10, 0x00}) == none);                                                             // (one that goes nowhere)
});
