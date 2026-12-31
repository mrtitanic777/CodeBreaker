// Tests of emulate/native_shadow.hpp: the recorder's tables read back as a Run (on tables written out by hand, whose meaning is checked
// word by word against what the recorder writes: tracer/cbtrace.h), and a shadow of a real run -- machine code on the prebuilt Unicorn,
// lifted by the built pcodecheck (they say so and pass when this machine has not built it).
//
// Notes:
//  - the recorder is linked in (emulate/tracer), not found as a DLL, so there is no enabled()/why_not()/require(): a shadow is
//    always there to make;
//  - the conditions are nodes of an ExprPool the Run owns (a shared_ptr<const Run> is held for as long as they are used), not shared
//    expression trees;
//  - tables that lie (an operation, kind or string that is not there, a node made of one after it, a constant wider than 64 bits) are a
//    FormatError;
//  - the place and the name of an input are typed (`Place`).
#include "emulate/native_shadow.hpp"

#include <filesystem>
#include <iostream>
#include <latch>
#include <thread>
#include <vector>

#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "emulate/pcode.hpp"
#include "emulate/tracer/libs.hpp"
#include "emulate/unicorn_uc.hpp"

using namespace cb;
using namespace cb::emulate;
using namespace cb::emulate::native_shadow;
namespace sfs = std::filesystem;

namespace {

constexpr std::uint64_t kNone = ~std::uint64_t{0};
using Words = std::vector<std::uint64_t>;

Words node(symbolic::Op op, std::uint64_t bits, std::uint64_t k0 = kNone, std::uint64_t k1 = kNone, std::uint64_t k2 = kNone, std::uint64_t lo = 0,
           std::uint64_t value_low = 0, std::uint64_t value_high = 0) {
    return {static_cast<std::uint64_t>(op), bits, k0, k1, k2, lo, value_low, value_high};
}
Words join(std::initializer_list<Words> parts) {
    Words out;
    for (const Words& p : parts) out.insert(out.end(), p.begin(), p.end());
    return out;
}

RawRun raw_of(const Words& nodes, const Words& path, const Words& trail, const Words& vars, const Words& lost, std::string_view strings,
              std::int64_t string_count) {
    RawRun r;
    r.nodes = nodes;
    r.path = path;
    r.trail = trail;
    r.vars = vars;
    r.lost = lost;
    r.strings = strings;
    r.string_count = string_count;
    return r;
}

}  // namespace

CB_TEST("emulate.native_shadow.decode_run_reads_the_tables", [] {
    using symbolic::Op;
    // node 0: x (32 bits, the name is string 0); node 1: 5; node 2: x == 5; node 3: not that
    const Words nodes = join({node(Op::Var, 32, kNone, kNone, kNone, 0, 0), node(Op::Const, 32, kNone, kNone, kNone, 0, 5),
                              node(Op::Eq, 0, 0, 1), node(Op::BNot, 0, 2)});
    const Words path = {0x401003, 1, 2, 0,    // a jump at 401003, taken, on node 2
                        0x401009, 0, 3, 2};   // a pin at 401009, not taken, on node 3
    const Words trail = {0x401003, 1, 0x401020, 0};
    // the input `a0` (an argument: where tag 1, its number), the register `EAX` (tag 2, string 2), what a call returned (no place)
    const Words vars = {1, 0, 1, 0, 32, 7, 0,    // a0
                        2, 1, 2, 2, 32, 9, 0,    // EAX in EAX
                        3, 3, 0, 0, 32, 4, 0};   // ret0
    const Words lost = {4, 4};
    const std::string strings = std::string("x") + '\0' + "a0" + '\0' + "EAX" + '\0' + "ret0" + '\0' + "why: a call was not modelled";
    // (the table of strings has "x", "a0", "EAX", "ret0" -- the lost string is the fifth)
    const RawRun raw = raw_of(nodes, path, trail, vars, lost, std::string_view(strings.data(), strings.size()), 5);
    const auto run = decode_run(raw);
    CB_CHECK_EQ(run->path.size(), std::size_t(2));
    CB_CHECK_EQ(run->path[0].site, 0x401003u);
    CB_CHECK(run->path[0].taken);
    CB_CHECK(run->path[0].kind == PathKind::Jump);
    CB_CHECK(run->path[0].condition->op == Op::Eq);
    CB_CHECK_EQ(run->path[0].condition->bits, 0u);
    CB_CHECK(run->path[0].condition->arg[0]->op == Op::Var);
    CB_CHECK_EQ(std::string(run->path[0].condition->arg[0]->name), "x");
    CB_CHECK_EQ(run->path[0].condition->arg[0]->bits, 32u);
    CB_CHECK_EQ(run->path[0].condition->arg[1]->value, 5u);
    CB_CHECK(!run->path[1].taken);
    CB_CHECK(run->path[1].kind == PathKind::Pin);
    CB_CHECK(run->path[1].condition->op == Op::BNot || run->path[1].condition->op == Op::Eq);   // (the pool may fold a double negation)
    CB_CHECK_EQ(run->trail.size(), std::size_t(2));
    CB_CHECK(run->trail[0].taken && !run->trail[1].taken);
    CB_CHECK_EQ(run->trail[1].site, 0x401020u);
    CB_CHECK_EQ(run->vars.size(), std::size_t(3));
    CB_CHECK(run->vars.at("a0").kind == VarKind::Arg);
    CB_CHECK_EQ(std::get<std::uint64_t>(run->vars.at("a0").where), 0u);
    CB_CHECK_EQ(run->vars.at("a0").value, 7u);
    CB_CHECK(run->vars.at("EAX").kind == VarKind::Reg);
    CB_CHECK_EQ(std::get<std::string>(run->vars.at("EAX").where), "EAX");
    CB_CHECK(run->vars.at("ret0").kind == VarKind::Carry || run->vars.at("ret0").kind == VarKind::Ret);
    CB_CHECK(std::holds_alternative<std::monostate>(run->vars.at("ret0").where));
    CB_CHECK_EQ(run->lost.size(), std::size_t(1));   // (the same string twice: one reason)
    CB_CHECK(run->lost.contains("why: a call was not modelled"));
    // the vars keep the order the inputs were made in
    CB_CHECK_EQ(run->vars.begin()->first, "a0");
});

CB_TEST("emulate.native_shadow.decode_run_empty_and_flags", [] {
    const RawRun none = raw_of({}, {}, {}, {}, {}, "", 0);
    const auto run = decode_run(none);
    CB_CHECK(run->path.empty() && run->trail.empty() && run->vars.empty() && run->lost.empty());
    RawRun counted = none;
    counted.pins = 2;
    counted.steps = 99;
    counted.off = 1;
    const auto flagged = decode_run(counted);
    CB_CHECK_EQ(flagged->pins, 2);
    CB_CHECK_EQ(flagged->steps, 99);
    CB_CHECK(flagged->off);
    CB_CHECK(!run->off);
});

CB_TEST("emulate.native_shadow.decode_run_refuses_tables_that_lie", [] {
    using symbolic::Op;
    const Words var = node(Op::Var, 32, kNone, kNone, kNone, 0, 0);
    const Words five = node(Op::Const, 32, kNone, kNone, kNone, 0, 5);
    // an operation that is not one
    CB_CHECK_THROWS_AS(FormatError, decode_run(raw_of({999, 32, kNone, kNone, kNone, 0, 0, 0}, {}, {}, {}, {}, "x\0", 1)));
    // a table that is not whole records
    CB_CHECK_THROWS_AS(FormatError, decode_run(raw_of({1, 2, 3}, {}, {}, {}, {}, "", 0)));
    // a node made of one that is not before it
    CB_CHECK_THROWS_AS(FormatError, decode_run(raw_of(join({var, node(Op::Add, 32, 0, 5)}), {}, {}, {}, {}, std::string_view("x\0", 2), 1)));
    // a node that wants a child and has none
    CB_CHECK_THROWS_AS(FormatError, decode_run(raw_of(join({var, node(Op::Neg, 32)}), {}, {}, {}, {}, std::string_view("x\0", 2), 1)));
    // a name that is not among the strings
    CB_CHECK_THROWS_AS(FormatError, decode_run(raw_of(node(Op::Var, 32, kNone, kNone, kNone, 0, 3), {}, {}, {}, {}, std::string_view("x\0", 2), 1)));
    // a constant wider than 64 bits
    CB_CHECK_THROWS_AS(FormatError, decode_run(raw_of(node(Op::Const, 128, kNone, kNone, kNone, 0, 5, 1), {}, {}, {}, {}, "", 0)));
    // a path entry on a node that is not there, of a kind that is not one
    CB_CHECK_THROWS_AS(FormatError, decode_run(raw_of(join({var, five}), {1, 1, 7, 0}, {}, {}, {}, std::string_view("x\0", 2), 1)));
    CB_CHECK_THROWS_AS(FormatError, decode_run(raw_of(join({var, five}), {1, 1, 0, 3}, {}, {}, {}, std::string_view("x\0", 2), 1)));
    // an input of a kind that is not one; a lost reason that is not a string
    CB_CHECK_THROWS_AS(FormatError, decode_run(raw_of({}, {}, {}, {0, 9, 0, 0, 32, 1, 0}, {}, std::string_view("x\0", 2), 1)));
    CB_CHECK_THROWS_AS(FormatError, decode_run(raw_of({}, {}, {}, {}, {5}, std::string_view("x\0", 2), 1)));
});

// ---- a shadow of a real run ------------------------------------------------------------------------------------------------

namespace {

sfs::path find_pcodecheck() {
    if (auto env = env::get("CB_PCODECHECK"); env && !env->empty()) return *env;
    // (the one build puts pcodecheck.exe beside the test program)
    const sfs::path beside = cb::fs::executable_path().parent_path() / "pcodecheck.exe";
    return sfs::exists(beside) ? beside : sfs::path();
}

Place register_input(const std::string& name, std::uint64_t value) {
    Place p;
    p.where = name;
    p.value = value;
    p.input = std::variant<std::int64_t, std::string>(name);
    return p;
}

// cmp eax, 5 ; jne +2 ; nop ; nop ; nop -- run with eax = `eax`, the shadow stepped before each instruction (a jump is told its way
// by the step after it). -> what the run made.
std::shared_ptr<const Run> follow(pcode::Lifter& lifter, std::uint64_t eax, std::uint64_t* final_address = nullptr) {
    constexpr std::uint64_t kBase = 0x401000;
    const Bytes code = {0x83, 0xF8, 0x05, 0x75, 0x02, 0x90, 0x90, 0x90};
    auto uc = unicorn_uc::open_x86(32);
    Shadow shadow(Setup::for_lifter(Kind::Flat32, lifter));
    uc->mem_map(kBase, 0x1000);
    uc->mem_write(kBase, code);
    uc->reg_write(*unicorn_uc::x86_register("EAX"), eax);
    const std::vector<Place> inputs = {register_input("EAX", eax)};
    shadow.enter(inputs, 32);
    std::uint64_t at = kBase;
    for (int i = 0; i < 8 && at < kBase + code.size(); ++i) {
        shadow.step(*uc, at);
        uc->emu_start(at, 0, 0, 1);
        at = uc->reg_read(*unicorn_uc::x86_register("EIP"));
    }
    if (final_address != nullptr) *final_address = at;
    return shadow.run();
}

}  // namespace

CB_TEST("emulate.native_shadow.follows_a_compare_and_jump", [] {
    const sfs::path exe = find_pcodecheck();
    const sfs::path languages = sfs::path(CB_SOURCE_DIR).parent_path() / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (exe.empty() || !sfs::exists(languages / "x86.sla")) {
        throw testing::Skipped("needs a built pcodecheck (and x86.sla) for the live native_shadow run");
    }
    pcode::LifterSet lifters(pcode::PcodeConfig{exe, languages});
    pcode::Lifter* lifter = lifters.get(pcode::Mode::X86Flat32);
    if (lifter == nullptr) {
        throw testing::Skipped("needs a pcodecheck that lifts x86 flat 32-bit");
    }
    // eax = 7: 7 != 5, the jump is taken and the first two nops are not run
    std::uint64_t end = 0;
    const auto taken = follow(*lifter, 7, &end);
    CB_CHECK_EQ(end, 0x401008u);
    CB_CHECK_EQ(taken->path.size(), std::size_t(1));
    if (taken->path.empty()) return;
    CB_CHECK(taken->path[0].kind == PathKind::Jump);
    CB_CHECK_EQ(taken->path[0].site, 0x401003u);
    CB_CHECK(taken->path[0].taken);
    CB_CHECK_EQ(taken->trail.size(), std::size_t(1));
    CB_CHECK(taken->trail[0].taken);
    symbolic::InputsMemo memo;
    const auto& over = symbolic::inputs(taken->path[0].condition, memo);
    CB_CHECK_EQ(over.size(), std::size_t(1));   // the condition is over the one input, EAX
    CB_CHECK(over.contains("EAX"));
    CB_CHECK(taken->vars.contains("EAX"));
    CB_CHECK(taken->vars.at("EAX").kind == VarKind::Reg);
    CB_CHECK_EQ(taken->vars.at("EAX").value, 7u);
    CB_CHECK(taken->steps >= 2);
    CB_CHECK(!taken->off);
    // eax = 5: equal, the jump is not taken and the run falls through to the nops
    const auto fell = follow(*lifter, 5, &end);
    CB_CHECK_EQ(end, 0x401008u);
    CB_CHECK_EQ(fell->path.size(), std::size_t(1));
    if (fell->path.empty() || fell->trail.empty()) return;
    CB_CHECK(!fell->path[0].taken);
    CB_CHECK(!fell->trail[0].taken);
});

// ---- two threads and one instruction ------------------------------------------------------------------------------------------

namespace {

constexpr std::uint64_t kLiftedAt = 0x401000, kReadAt = 0x401800;

// Where the two threads stand. The first is held inside the instruction it follows, at the memory it reads there.
struct Meeting {
    std::latch second_lifts{1}, first_reads{1}, second_is_done{1};
};
Meeting* g_meeting = nullptr;
thread_local bool g_is_first = false;
decltype(tracer::UcLib::mem_read) g_mem_read = nullptr;

template <class Size>
uc_err held_mem_read(uc_engine* engine, std::uint64_t address, void* bytes, Size size) {
    if (g_is_first && address == kReadAt) {
        g_meeting->first_reads.count_down();
        g_meeting->second_is_done.wait();
    }
    return g_mem_read(engine, address, bytes, size);
}

// The recorder's table of Unicorn's functions with that read in it, for as long as this lives.
class HeldReads {
public:
    explicit HeldReads(Meeting& meeting) : before_(&tracer::detail::init_tables()), held_(*before_) {
        g_meeting = &meeting;
        g_mem_read = held_.uc.mem_read;
        held_.uc.mem_read = &held_mem_read;
        tracer::detail::in_force.store(&held_, std::memory_order_release);
    }
    ~HeldReads() { tracer::detail::in_force.store(before_, std::memory_order_release); }
    HeldReads(const HeldReads&) = delete;
    HeldReads& operator=(const HeldReads&) = delete;

private:
    const tracer::detail::Tables* before_;
    tracer::detail::Tables held_;
};

}  // namespace

// The second thread has found the instruction not yet known, and brings its reading of it while the first is in the middle of its own.
// It then lifts many others, each as long and with an operation of its own name: a record let go of too early is one of theirs by the
// time the first thread goes on, and that name is then among what the first thread's run lost.
CB_TEST("emulate.native_shadow.an_instruction_two_threads_lift_at_once_stays_as_it_is", [] {
    constexpr int kOperations = 60, kOthers = 400;
    std::string read = "2 LOAD u:100:4 c:0:4 c:401800:4", other = "2 COPY u:100:4 r:0:4";
    for (int i = 1; i < kOperations; ++i) {
        read += ";COPY u:100:4 r:0:4";
        other += ";CALLOTHER u:100:4 @of_another r:0:4";
    }

    Meeting meeting;
    Setup setup;
    setup.mode = "x86-32-flat";
    setup.registers = {{"EAX", 0, 4}};
    setup.line = [&](ByteView, std::uint64_t offset) {
        if (offset != kLiftedAt) return other;
        if (!g_is_first) {
            meeting.second_lifts.count_down();
            meeting.first_reads.wait();
        }
        return read;
    };
    // (bytes no program has: what is lifted is kept for the life of the process)
    const Bytes code(0x1000, 0xF1);
    auto machine = [&] {
        auto uc = unicorn_uc::open_x86(32);
        uc->mem_map(kLiftedAt, 0x1000);
        uc->mem_write(kLiftedAt, code);
        return uc;
    };
    const auto uc_first = machine(), uc_second = machine();
    Shadow first(setup), second(setup), others(setup);
    const std::vector<Place> inputs = {register_input("EAX", 7)};
    first.enter(inputs, 32);
    second.enter(inputs, 32);
    others.enter(inputs, 32);
    {
        const HeldReads held(meeting);
        std::thread thread([&] {
            second.step(*uc_second, kLiftedAt);
            for (int i = 1; i <= kOthers; ++i) others.step(*uc_second, kLiftedAt + static_cast<std::uint64_t>(i));
            meeting.second_is_done.count_down();
        });
        g_is_first = true;
        meeting.second_lifts.wait();
        first.step(*uc_first, kLiftedAt);
        g_is_first = false;
        thread.join();
    }
    CB_CHECK(others.run()->lost.contains("userop:of_another"));
    for (Shadow* one : {&first, &second}) {
        const auto run = one->run();
        CB_CHECK_EQ(run->steps, 1u);
        CB_CHECK(run->lost.empty());
        CB_CHECK(!run->off);
    }
});
