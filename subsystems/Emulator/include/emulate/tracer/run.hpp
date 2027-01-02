// run.h -- one run's state and record: what trace_function's closures (hook_code, hook_block,
// hook_mem, hook_write, hook_unmapped, hook_intr, _branch_hook) share through `rec` and their
// little lists, here as one struct the hooks get as their user data.
#pragma once
#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "emulate/native_trace.hpp"
#include "emulate/tracer/cbtrace.h"
#include "emulate/tracer/decode.hpp"
#include "emulate/tracer/libs.hpp"
#include "emulate/tracer/shadow.hpp"

namespace cb::emulate::tracer {

constexpr uint64_t PAGE = 0x1000;
constexpr int64_t MAX_MEM = 40000;          // emulator._MAX_MEM
constexpr int64_t MAX_PATH_ = 20000;        // emulator._MAX_PATH
constexpr int64_t MAX_MAPS = 512;           // emulator._MAX_MAPS
constexpr int64_t MAX_MEMOPS = 3000000;     // emulator._MAX_MEMOPS
constexpr int64_t BRANCH_CAP = 4096;        // emulator._BRANCH_CAP
constexpr int64_t MAX_CALLS = 256;          // imports entered that are written down
constexpr uint64_t RETSENT_BASE = 0xB1B10000ull;
constexpr uint64_t OUT_HANDLE = 0x0000A100ull;

// A code range as in the file, with what was decoded of it (one entry of trace_function's `statics`).
struct Static {
    uint64_t lo = 0, hi = 0;
    std::vector<uint8_t> image;
    std::unordered_map<uint64_t, InsnInfo> insns;            // address -> instruction
    std::unordered_map<uint64_t, Straight> blocks;           // address << 32 | size -> straight run
};

// What runs of one program share: its code ranges with what was decoded of them (emulator._INSN), the decoded
// conditional jumps (_DECODED), and the numbers given to module hashes. Owned by whoever runs the tracer (the
// emulator session; the C interface keeps one for the process) and guarded for runs on several threads.
class TraceCache {
  public:
    // A code range as it is in the file (`image` is hi - lo bytes). -> its id.
    int32_t add_static(uint64_t lo, uint64_t hi, const uint8_t *image);
    Static *static_by_id(int32_t id);                                           // null for an id never given
    const Branchy &branchy(uc_engine *uc, int32_t sha_id, uint64_t address);   // _DECODED
    int32_t intern_sha(const std::string &sha);                                // a small number for a module's hash
    std::mutex lock;                                                           // guards the statics' own caches too

  private:
    std::vector<std::unique_ptr<Static>> statics_;                              // (never freed while the cache lives)
    std::unordered_map<uint64_t, Branchy> decoded_;                             // sha id << 32 | address
    std::unordered_map<std::string, int32_t> shas_;
};

struct Call {
    uint64_t pc = 0;
    bool has_target = false;
    uint64_t target = 0;
    bool into_func = false;
    int state = 0;                             // 0 plain, 1 resolved by the next instruction, 2 a stand-in
    uint64_t resolved = 0;
    bool external = false;
    int64_t api = 0;
    bool has_ret_sentinel = false;
    int64_t ret_sentinel = 0;
    bool has_args = false;
    uint64_t args[6] = {0};
    uint64_t ecx = 0, edx = 0;
    bool has_argc = false;
    int64_t argc = 0;
};

struct Compare {                              // the compare in force: (mnemonic, size, a, b, at_a, at_b)
    bool has = false;
    int mn = 0, size = 0;
    uint64_t a = 0, b = 0;
    bool has_at_a = false, has_at_b = false;
    uint64_t at_a = 0, at_b = 0;
};

// The place a run is watched at for coming back to, and everything as it was there (endless.cpp).
struct Endless {
    static constexpr size_t REGISTERS = 16, NUMBERS = 16;     // (the coprocessor's and the SSE registers are the numbers, 128 bits each)
    bool kept = false;
    uint64_t at = 0;
    int64_t next = 0;                          // the instruction count the next place is kept at
    std::array<uint64_t, REGISTERS> registers{};
    std::array<uint64_t, 2 * NUMBERS> numbers{};
    std::vector<uint8_t> stack;
    int rounds = 0;                            // how often it was come back to, all of this the same
    int64_t round_writes = 0;                  // the writes of the last round
    int64_t insns = 0, writes = 0, calls = 0, by_call = 0, entered = 0, counted = 0, bogus = 0, by_turn = 0, by_host = 0;
    size_t mapped = 0;
    int64_t look_at_stack = 0;                 // the instruction count the stack pointer is looked at next
};

struct Run {
    uc_engine *uc = nullptr;
    uint32_t flags = 0;
    TraceCache *cache = nullptr;
    int32_t sha_id = 0;
    int64_t insn_cap = 0, stub_ret = 0, stub_cleanup = 0;
    int64_t gov_n = 0, gov_ceil = 0;
    uint64_t func_lo = 0, func_hi = 0, sec_lo = 0, sec_hi = 0, pads_lo = 0, pads_hi = 0;
    uint64_t quiet_lo = 0, quiet_hi = 0, lean_low_end = 0, lean_high_begin = 0;
    uint64_t watch_lo = 0, watch_hi = 0;                    // reads in [lo, hi) are noted by place (none: both 0)
    std::vector<Static *> statics;
    std::unordered_set<uint64_t> init_pages, mapped;
    std::unordered_map<uint64_t, int64_t> sentinels;          // landing address -> place
    // the machine's own of both, the same for all its runs (none: the two above are all)
    const std::unordered_map<uint64_t, int64_t> *common_sentinels = nullptr;
    const std::unordered_set<uint64_t> *common_mapped = nullptr;
    const int64_t *place_of(uint64_t address) const {
        const auto &m = common_sentinels ? *common_sentinels : sentinels;
        const auto it = m.find(address);
        return it == m.end() ? nullptr : &it->second;
    }
    bool is_mapped(uint64_t base) const { return mapped.count(base) != 0 || (common_mapped && common_mapped->count(base) != 0); }
    size_t mapped_count() const { return mapped.size() + (common_mapped ? common_mapped->size() : 0); }
    std::function<int(int32_t index, int64_t *out, int32_t cap)> resolver;   // an import entered (see cbtrace.h cbt_resolver)
    // what a call of a landing pad takes off the stack, in dwords, by the address it returns to and the pad's number; -1: not known (what was pushed is counted)
    // (-1-n: nothing, and it was given n)
    std::function<int64_t(uint64_t ret, int64_t pad)> pad_count;
    static constexpr int64_t LEFT = int64_t(1) << 40;   // taken from a pad's number in `api_calls`: its caller takes the arguments off
    // what an import that gives out memory returns, by its place; -1: it is none (stub_ret is)
    std::function<int64_t(int64_t hit)> memory_of;
    // what the first stand-ins return, in order, and how many were called; those `uncounted` says are not of the order
    std::vector<int64_t> in_order;
    int64_t counted = 0;
    std::function<bool(int64_t hit)> uncounted;
    std::function<bool(int64_t hit)> on_number_stack;   // (they take nothing off the stack, whatever was pushed)
    std::function<bool(int64_t hit)> pops_a_number;     // (one number fewer is on the coprocessor's stack behind them)
    std::function<bool(int64_t hit)> long_number;       // (EDX holds the upper half of what they give)
    std::function<bool(int64_t hit)> leaves_arguments;  // (known to take nothing off the stack: their caller does, wherever)
    std::function<bool(int64_t hit)> counted_by_call;   // (their arguments are counted call by call, by `pad_count`)
    // the dword given back through a pointer to a local, by the call's turn and the argument's number, and its place (none: nothing is)
    std::function<std::pair<uint32_t, int64_t>(int64_t turn, int64_t argument)> gives_back;
    // how many dwords an import fills through a pointer it is given, by its place and the argument's number (native_trace::Options::fills)
    std::function<native_trace::Options::Filled(int64_t hit, int64_t argument)> fills;
    std::function<void(uint64_t address)> entered;          // told of each address code is entered at (native_trace::Options::leftovers), or none
    Shadow *shadow = nullptr;                               // the path explorer's, or none
    native_trace::StackLog *stack_log = nullptr;            // what happens in the stack, or none
    std::unordered_map<int64_t, std::vector<int64_t>> answers; // the resolver's answer per import, this run
    bool fast = false, lean = false, reads = false, quiet = false, stop_wild = false, stub = false;
    bool unique = false, branches = false, pads = false, saving = false;
    // A kept machine's hooks stay on between runs, the instruction hook too, so that a run gone one instruction at a time does not have to throw
    // away the translated code to get it: until `code_armed` the instruction hook does nothing.
    bool persistent_code = false, code_armed = true;

    // memory put back after the run (reuse): pages saved by the host before it, and by the hooks
    std::unordered_set<uint64_t> saved_keys;
    std::vector<uint64_t> saved_base;
    std::vector<std::vector<uint8_t>> saved_data;
    std::vector<bool> saved_none;                            // the page was not there before

    // A jump through a pointer to nothing and a call of an import land in zeros, and Unicorn would translate a hundred and more `add [eax], al` for a
    // run that stops at the second (it sorts every call the block makes into one list, which made it most of the time the judge took). An
    // instruction that ends the block is put a little way in while it is translated, and taken out again before the first of them runs. The pages
    // mapped on demand and the imports' landing places are not executable, so that Unicorn asks (hook_fetch) before it reads code from them.
    bool fetching = false;                                   // a block is being translated from such a page, or was and has not run yet
    uint64_t fence_at = 0;                                   // where the instruction is now (0: nowhere)
    uint64_t fence_page = 0;                                 // the page to make executable when the block runs (0: none): one landing is enough
    std::vector<uint64_t> fences;                            // where this run's short blocks end
    uint64_t land_lo = 0, land_hi = 0;                       // the imports' landing places: never executable, so each has a short block

    // the record
    int64_t insn_count = 0;
    bool truncated = false, governed = false, dirty = false, ran_into_zeros = false;
    int64_t memops = -1, writes_seen = -1, stuck = -1, bogus = -1, stubbed = -1;
    int64_t lean_seen = 0;
    int64_t counted_calls = 0;                               // calls whose arguments were counted call by call
    int64_t given_by_turn = 0, given_by_host = 0;            // what stand-ins gave through pointers out of the stack: by which call it was, and always the same
    Endless endless;
    std::vector<uint64_t> path;
    std::vector<uint64_t> mn_addr;
    std::vector<const std::string *> mn_text;
    std::vector<bool> mn_dead;
    std::unordered_map<uint64_t, size_t> mn_index;
    std::deque<InsnInfo> owned;                              // texts decoded from memory, not the file
    std::vector<Call> calls;
    std::vector<uint64_t> reads_rec, writes_rec;             // CBT_MEM_WORDS / CBT_LEAN_WORDS each
    std::vector<uint64_t> pages0_base;
    std::vector<uint8_t> pages0_data;
    std::unordered_set<uint64_t> pages0_keys;
    std::vector<uint64_t> lazy;
    std::vector<int64_t> deps;
    std::vector<int64_t> api_calls;
    int64_t napi_calls = 0;
    bool api_calls_set = false;
    std::vector<uint64_t> vxd;
    std::vector<uint64_t> branch_log;
    std::unordered_set<uint64_t> watched;                    // address << 8 | size

    // the hooks' own state
    std::vector<uc_hook> hooks;
    int64_t pending = -1;                                    // a call whose destination is the next instruction
    int zeros = 0;
    std::uint64_t ran_to = 0;                                // the end of the instruction or straight run that ran last
    bool skip_set = false;
    uint64_t skip = 0;
    bool switched = false;
    const Straight *last = nullptr;                          // the straight run being executed
    std::vector<uint64_t> last_new;                          // ... and the instructions first seen in it
    std::unordered_set<uint64_t> seen_blocks;
    // the straight runs this run has met, by (address, size): a loop meets the same few again and again, and takes no lock or search for them
    struct BlockSlot {
        uint64_t key = 0;
        const Straight *info = nullptr;
    };
    BlockSlot block_slots[256];
    // the branch log's
    bool pend = false;
    uint64_t pend_addr = 0, pend_target = 0, pend_next = 0;
    Compare pend_cmp, cmp;
    std::unordered_map<int, std::pair<uint64_t, int>> loaded; // 32-bit register -> (address, size)

    int64_t hook_error = 0, uc_err = 0;
    cbt_result result;
    std::vector<uint64_t> out_calls, out_mn;
    std::string out_text;

    bool init_page(uint64_t page) const { return init_pages.count(page) != 0; }
    void stop() { ucl().emu_stop(uc); }
    bool has_mnemonic(uint64_t a) const { return mn_index.count(a) != 0; }
    void add_mnemonic(uint64_t a, const std::string *text) {
        mn_index[a] = mn_addr.size();
        mn_addr.push_back(a);
        mn_text.push_back(text);
        mn_dead.push_back(false);
    }
    void drop_mnemonic(uint64_t a) {
        auto it = mn_index.find(a);
        if (it != mn_index.end()) {
            mn_dead[it->second] = true;
            mn_index.erase(it);
        }
    }
    void save_page(uint64_t base);                           // what the page holds now, once
};

// the hooks (recorder.cc, memory.cc, imports.cc, branches.cc)
void code_step(Run *r, uint64_t address, uint32_t size);
void hook_code(uc_engine *uc, uint64_t address, uint32_t size, void *user);
void hook_block(uc_engine *uc, uint64_t address, uint32_t size, void *user);
void settle(Run *r);
void hook_mem(uc_engine *uc, uc_mem_type type, uint64_t address, int size, int64_t value, void *user);
void hook_write(uc_engine *uc, uc_mem_type type, uint64_t address, int size, int64_t value, void *user);
void hook_watch(uc_engine *uc, uc_mem_type type, uint64_t address, int size, int64_t value, void *user);
void hook_store(uc_engine *uc, uc_mem_type type, uint64_t address, int size, int64_t value, void *user);
void hook_registers(uc_engine *uc, uint64_t address, uint32_t size, void *user);
bool hook_unmapped(uc_engine *uc, uc_mem_type type, uint64_t address, int size, int64_t value, void *user);
bool hook_fetch(uc_engine *uc, uc_mem_type type, uint64_t address, int size, int64_t value, void *user);
void lift_fence(Run *r);                                     // the page as it was again (Run::fetching)
bool at_fence(Run *r, uint64_t address, uint32_t size);      // a crawl came to where a short block ends: it goes on with what the page holds
void hook_intr(uc_engine *uc, uint32_t intno, void *user);
int stand_in(Run *r, uint64_t address, int64_t hit);        // 0 answered, 1 go on, 2 stop
void hook_branch(uc_engine *uc, uint64_t address, uint32_t size, void *user);
bool never_ends(Run *r, uint64_t address);                   // the run came back to where it was: ended as at the step limit
bool left_the_stack(Run *r);                                 // the run went down out of its stack: ended the same way
int restore(Run *r);
// The hooks of a run, in trace_function's order (and a fast run gone one instruction at a time); detach takes them off.
// 0, or Unicorn's error code.
int attach(Run *r);
int attach_code(Run *r);
int detach(Run *r);

}  // namespace cb::emulate::tracer
