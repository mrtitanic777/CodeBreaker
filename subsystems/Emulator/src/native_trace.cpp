// emulate/native_trace.cpp -- see native_trace.hpp.
#include "emulate/native_trace.hpp"

#include <algorithm>
#include <array>
#include <format>

#include "core/error.hpp"
#include "core/text.hpp"
#pragma warning(push, 0)
#include <unicorn/x86.h>
#pragma warning(pop)

#include "emulate/tracer/cbtrace.h"
#include "emulate/tracer/run.hpp"

namespace cb::emulate::native_trace {

namespace tr = cb::emulate::tracer;

std::string_view to_text(Access a) {
    switch (a) {
        case Access::Read: return "read";
        case Access::Write: return "write";
        case Access::Fetch: return "fetch";
        case Access::Other: return "?";
    }
    return "?";
}

std::string_view to_text(CompareOp op) {
    static constexpr std::string_view kNames[9] = {"cmp", "test", "sub", "and", "or", "dec", "inc", "add", "xor"};
    return kNames[static_cast<std::size_t>(op)];
}

bool takes_numbers(std::string_view import) {
    static constexpr std::string_view kNames[] = {"_ftol", "_CIacos", "_CIasin", "_CIatan", "_CIatan2", "_CIcos", "_CIcosh", "_CIexp",
                                                  "_CIfmod", "_CIlog", "_CIlog10", "_CIpow", "_CIsin", "_CIsinh", "_CIsqrt", "_CItan", "_CItanh"};
    return std::ranges::find(kNames, import) != std::end(kNames);
}

bool takes_a_number_off(std::string_view import) {
    return import == "_ftol" || import == "_CIpow" || import == "_CIatan2" || import == "_CIfmod";
}

bool gives_a_long_number(std::string_view import) { return import == "_ftol"; }

bool leaves_its_arguments(const ImportName& import) {
    static constexpr std::string_view kAnyNumber[] = {"wsprintfA", "wsprintfW", "DbgPrint", "ShellMessageBoxA", "ShellMessageBoxW"};
    if (std::ranges::find(kAnyNumber, import.name) != std::end(kAnyNumber)) return true;
    const std::string module = text::upper(import.dll);
    if (!module.starts_with("MSVCRT") && !module.starts_with("CRTDLL")) return false;
    if (const std::size_t kind = import.name.find("@Y"); import.name.starts_with('?')) return kind != std::string::npos && import.name.substr(kind, 3) == "@YA";
    // (the C library's own that take their arguments off or move the stack; a number in place of a name says nothing)
    static constexpr std::string_view kTakesThemOff[] = {"#", "_adj_", "_CxxThrow", "__CxxLongjmpUnwind", "__CxxCallUnwind", "_EH_prolog", "_chkstk", "_alloca_probe"};
    return import.name.find('@') == std::string::npos && std::ranges::none_of(kTakesThemOff, [&](std::string_view start) { return import.name.starts_with(start); });
}

// ---- the cache -----------------------------------------------------------------------------------------------

struct TraceCache::Impl {
    tr::TraceCache cache;
};

TraceCache::TraceCache() : impl_(std::make_unique<Impl>()) {}
TraceCache::~TraceCache() = default;

StaticId TraceCache::add_code(std::uint64_t lo, ByteView image) {
    return impl_->cache.add_static(lo, lo + image.size(), image.data());
}

// ---- one run -------------------------------------------------------------------------------------------------

// The hooks a host keeps, and what they were made for.
struct HookHost::Impl {
    std::unique_ptr<tr::Run> run;
    uc_struct* engine = nullptr;
    std::array<std::uint64_t, 10> shape{};
    std::size_t base = 0;   // how many hooks the set has (a run gone one instruction at a time adds one)
    bool hooked = false;
    ~Impl() {
        if (hooked && run) tr::detach(run.get());
    }
};

void forget_code(uc_struct* engine, std::uint64_t begin, std::uint64_t end) {
    tracer::ucl().ctl(engine, UC_CTL_WRITE(UC_CTL_TB_REMOVE_CACHE, 2), begin, end);
}

void close_landing(uc_struct* engine, std::uint64_t begin, std::uint64_t size) {
    tracer::ucl().mem_protect(engine, begin, size, UC_PROT_READ | UC_PROT_WRITE);
}

HookHost::HookHost() : impl_(std::make_unique<Impl>()) {}
HookHost::~HookHost() = default;

struct TraceRun::Impl {
    uc_struct* engine = nullptr;
    Options options;
    std::unique_ptr<tr::Run> owned;                      // this run's own state and hooks (no host)
    tr::Run* run = nullptr;
    HookHost::Impl* host = nullptr;
    // The import at a place, in the list this run goes by.
    const ImportName& name_at(std::int64_t place) const {
        const auto& list = options.common && options.sentinels.empty() ? options.common->sentinels : options.sentinels;
        return list.at(static_cast<std::size_t>(place)).import;
    }
    std::exception_ptr raised;                           // what the resolver threw, carried out of the run
    bool attached = false;

    // An import entered: its argument count and what it gives back, as cbtrace.h's resolver wants them.
    int resolve(std::int32_t index, std::int64_t* out, std::int32_t cap) {
        try {
            const ImportName& import = name_at(index);
            ImportAnswer answer;
            if (import.dll == "CALLBACK") {
                answer.argc = 0;
            } else if (options.resolver) {
                answer = options.resolver(import);
            }
            out[0] = answer.argc ? *answer.argc : -1;
            out[1] = 0;
            if (answer.argc && *answer.argc != 0 && import.dll != "CALLBACK") {
                const std::int64_t n = std::min<std::int64_t>(static_cast<std::int64_t>(answer.outs.size()), cap);
                out[1] = n;
                for (std::int64_t k = 0; k < n; ++k) {
                    out[2 + 2 * k] = answer.outs[static_cast<std::size_t>(k)].index;
                    out[3 + 2 * k] = answer.outs[static_cast<std::size_t>(k)].value.value_or(-1);
                }
            }
            return 0;
        } catch (...) {                                  // carried out of the run, thrown by start()
            if (!raised) raised = std::current_exception();
            return 1;
        }
    }

    std::string api_text(std::int64_t code) const {
        if (code < -tr::Run::LEFT) return std::format("CALLBACK!{}C", -(code + tr::Run::LEFT) - 1);
        if (code < 0) return std::format("CALLBACK!{}", -code - 1);
        const ImportName& n = name_at(code);
        return n.dll + "!" + n.name;
    }

    void sync_governor() const {
        if (options.governor) options.governor->n = run->gov_n;
    }
};

TraceRun::TraceRun(uc_struct* engine, Options options) : impl_(std::make_unique<Impl>()) {
    CB_ASSERT(options.cache != nullptr && options.governor != nullptr, "a run needs a cache and a governor");
    Impl& s = *impl_;
    s.engine = engine;
    s.options = std::move(options);
    const Options& o = s.options;
    // With a host the state is the host's one object, made new for each run, and the hooks that are on it stay if they are the set this run needs.
    HookHost::Impl* host = o.host ? o.host->impl_.get() : nullptr;
    const std::array<std::uint64_t, 10> shape = {o.fast ? 1u : 0u, o.lean ? 1u : 0u, o.reads ? 1u : 0u, o.branches ? 1u : 0u,
                                                o.branches ? o.func.lo : 0, o.branches ? o.func.hi : 0, o.lean_low_end, o.lean_high_begin,
                                                 o.watch ? o.watch->lo : 0, o.watch ? o.watch->hi : 0};
    bool keep = false;
    std::vector<uc_hook> kept;
    if (host) {
        if (!host->run) host->run = std::make_unique<tr::Run>();
        keep = host->hooked && host->engine == engine && host->shape == shape;
        if (keep) {
            kept = std::move(host->run->hooks);
        } else if (host->hooked) {
            tr::detach(host->run.get());
            host->hooked = false;
        }
        *host->run = tr::Run();
        s.run = host->run.get();
        s.host = host;
    } else {
        s.owned = std::make_unique<tr::Run>();
        s.run = s.owned.get();
    }
    tr::Run& r = *s.run;
    if (keep) r.hooks = std::move(kept);
    if (keep) {   // (a run that ended in an error may have left its extra hook)
        while (r.hooks.size() > host->base) {
            tracer::ucl().hook_del(engine, r.hooks.back());
            r.hooks.pop_back();
        }
    }
    r.cache = &o.cache->impl().cache;
    r.uc = engine;
    r.flags = 0;
    r.fast = o.fast;
    r.persistent_code = host != nullptr && o.fast;   // (a host keeps the instruction hook on, unarmed, for the run that goes one instruction at a time)
    r.code_armed = !r.persistent_code;
    r.lean = o.lean;
    r.reads = o.reads;
    r.quiet = o.quiet.has_value();
    r.stop_wild = o.stop_wild;
    r.stub = o.stub;
    r.unique = o.unique;
    r.branches = o.branches;
    r.shadow = o.shadow;   // the path explorer's symbolic shadow: stepped before each instruction
    if (o.stack_log != nullptr && (o.fast || host != nullptr)) throw UsageError("native_trace: a stack log needs a run of one instruction at a time, without a host");
    r.stack_log = o.stack_log;
    r.pads = o.pads.has_value();
    r.saving = o.saved.has_value();
    r.sha_id = r.cache->intern_sha(o.module_hash);
    r.insn_cap = o.insn_cap;
    r.stub_ret = o.stub_ret;
    r.in_order = o.answers;
    if (o.given_back)
        r.gives_back = [this](std::int64_t turn, std::int64_t argument) {
            const GivenBack& g = *impl_->options.given_back;
            const std::int64_t place = GivenBack::place_of(turn, argument);
            const auto own = g.by_place.find(place);
            return std::pair(own != g.by_place.end() ? own->second : g.value, place);
        };
    if (o.fills) r.fills = [this](std::int64_t place, std::int64_t argument) { return impl_->options.fills(impl_->name_at(place), argument); };
    if (o.counted_by_call) r.counted_by_call = [this](std::int64_t place) { return impl_->options.counted_by_call(impl_->name_at(place)); };
    r.on_number_stack = [this](std::int64_t place) { return takes_numbers(impl_->name_at(place).name); };
    r.pops_a_number = [this](std::int64_t place) { return takes_a_number_off(impl_->name_at(place).name); };
    r.long_number = [this](std::int64_t place) { return gives_a_long_number(impl_->name_at(place).name); };
    r.leaves_arguments = [this](std::int64_t place) { return leaves_its_arguments(impl_->name_at(place)); };
    if (o.uncounted) r.uncounted = [this](std::int64_t place) { return impl_->options.uncounted(impl_->name_at(place)); };
    r.stub_cleanup = o.stub_cleanup;
    r.gov_n = o.governor->n;
    r.gov_ceil = o.governor->ceil;
    r.func_lo = o.func.lo;
    r.func_hi = o.func.hi;
    r.sec_lo = o.image.lo;
    r.sec_hi = o.image.hi;
    if (o.pads) {
        r.pads_lo = o.pads->lo;
        r.pads_hi = o.pads->hi;
        r.pad_count = o.pad_count;
    }
    if (o.memory && o.memory->blocks > 0)
        r.memory_of = [this, given = std::int64_t{0}](std::int64_t place) mutable -> std::int64_t {
            const GivenMemory& m = *impl_->options.memory;
            if (!m.gives(impl_->name_at(place))) return -1;
            const std::int64_t n = std::min(given++, m.blocks - 1);
            return static_cast<std::int64_t>(m.base + m.block * static_cast<std::uint64_t>(n));
        };
    if (o.watch) {
        r.watch_lo = o.watch->lo;
        r.watch_hi = o.watch->hi;
    }
    if (o.quiet) {
        r.quiet_lo = o.quiet->lo;
        r.quiet_hi = o.quiet->hi;
    }
    if (o.leftovers)
        r.entered = [this](std::uint64_t address) {
            const Options::Leftovers& l = *impl_->options.leftovers;
            if (!l.is_function(address)) return;
            uc_engine* const uc = impl_->run->uc;
            const std::uint64_t sp = tracer::reg(uc, UC_X86_REG_ESP), from = std::max(l.lowest, sp - std::min(sp, Options::Leftovers::kBelow));
            if (from >= sp) return;
            const std::vector<std::uint8_t> fill(static_cast<std::size_t>(sp - from), l.byte);
            tracer::ucl().mem_write(uc, from, fill.data(), fill.size());   // (no stack there: nothing to fill)
        };
    if (o.landing) {
        r.land_lo = o.landing->lo;
        r.land_hi = o.landing->hi;
    }
    r.lean_low_end = o.lean_low_end;
    r.lean_high_begin = o.lean_high_begin;
    for (StaticId id : o.statics) {
        tr::Static* code = r.cache->static_by_id(id);
        if (code == nullptr) throw UsageError(std::format("native_trace: no code range {}", id));
        r.statics.push_back(code);
    }
    r.init_pages.insert(o.init_pages.begin(), o.init_pages.end());
    r.mapped.insert(o.mapped.begin(), o.mapped.end());
    if (o.saved) r.saved_keys.insert(o.saved->begin(), o.saved->end());
    for (std::size_t i = 0; i < o.sentinels.size(); ++i) {
        r.sentinels.emplace(o.sentinels[i].address, static_cast<std::int64_t>(i));   // (a repeated address keeps the first place)
    }
    if (o.common) {
        r.common_mapped = &o.common->mapped;
        if (o.sentinels.empty()) r.common_sentinels = &o.common->places;
    }
    Impl* self = &s;
    r.resolver = [self](std::int32_t index, std::int64_t* out, std::int32_t cap) { return self->resolve(index, out, cap); };
    if (!keep) {
        if (const int e = tr::attach(&r)) {
            tr::detach(&r);
            throw EmulationError(std::format("native_trace: a hook could not be attached (unicorn error {})", e));
        }
        if (host) {   // (code translated under another set of hooks is not trusted under this one)
            tracer::ucl().ctl(engine, UC_CTL_WRITE(UC_CTL_TB_FLUSH, 0));
            host->hooked = true;
            host->engine = engine;
            host->shape = shape;
            host->base = r.hooks.size();
        }
    }
    s.attached = host == nullptr;   // (a host's hooks are the host's to take off)
}

TraceRun::~TraceRun() {
    if (impl_ && impl_->attached && impl_->run) tr::detach(impl_->run);
}

void TraceRun::before_host_start() { impl_->raised = nullptr; }

void TraceRun::after_host_start() {
    Impl& s = *impl_;
    s.sync_governor();
    if (s.raised) {
        std::exception_ptr e = s.raised;
        s.raised = nullptr;
        std::rethrow_exception(e);
    }
    if (s.run->hook_error == 2) {                        // a read a hook could not make
        throw EmulationError(std::format("native_trace: a hook could not read the guest (unicorn error {})", s.run->uc_err));
    }
}

int TraceRun::start(std::uint64_t begin, std::uint64_t until, std::size_t count) {
    before_host_start();
    const uc_err status = tracer::ucl().emu_start(impl_->engine, begin, until, 0, count);
    tr::lift_fence(impl_->run);
    after_host_start();
    return static_cast<int>(status);
}

int TraceRun::run(std::uint64_t begin, std::uint64_t until) {
    Impl& s = *impl_;
    // The recorder ends the run at the cap, and says so. Unicorn's own count is only there should that fail: it also takes the instructions that are
    // met a second time (at_fence), more or fewer of them by what earlier runs left translated on a kept machine, and a run that it ended passed for
    // a fault, on one day and not on another. Each of them is met once more at most, so twice the cap is never reached first.
    const std::size_t cap = 2 * static_cast<std::size_t>(s.options.insn_cap) + 1;
    int status = 0;
    if (s.options.fast) {
        status = start(begin, until);
        if (switched() && !s.run->persistent_code) {      // from here on, one instruction at a time (with a kept machine the first start goes on that way by itself)
            attach_code();
            tracer::ucl().ctl(s.engine, UC_CTL_WRITE(UC_CTL_TB_FLUSH, 0));
            status = start(tracer::reg(s.engine, UC_X86_REG_EIP), until, cap);
        }
    } else {
        status = start(begin, until, cap);
    }
    settle();
    return status;
}

bool TraceRun::switched() const { return impl_->run->switched; }

void TraceRun::attach_code() {
    if (const int e = tr::attach_code(impl_->run)) {
        throw EmulationError(std::format("native_trace: a hook could not be attached (unicorn error {})", e));
    }
}

void TraceRun::settle() {
    tr::settle(impl_->run);
}

bool TraceRun::truncated() const { return impl_->run->truncated; }

std::int64_t TraceRun::lean_seen() const { return impl_->run->lean_seen; }

void TraceRun::detach() {
    Impl& s = *impl_;
    s.attached = false;
    if (s.host) {   // only what the run added to the host's set (the instruction hook of a run gone one instruction at a time)
        std::vector<uc_hook>& hooks = s.run->hooks;
        bool bad = false;
        while (hooks.size() > s.host->base) {
            if (tracer::ucl().hook_del(s.run->uc, hooks.back()) != UC_ERR_OK) bad = true;
            hooks.pop_back();
        }
        if (bad) throw EmulationError("native_trace: a hook could not be taken off");
        return;
    }
    if (tr::detach(s.run)) throw EmulationError("native_trace: a hook could not be taken off");

}

void TraceRun::restore() {
    if (const int e = tr::restore(impl_->run)) {
        throw EmulationError(std::format("native_trace: the saved pages could not be put back (unicorn error {})", e));
    }
}

namespace {

// Rows of `width` words in a flat array (the recorder keeps its fixed-width records that way).
template <std::size_t Width, class F>
void for_rows(const std::vector<std::uint64_t>& words, F&& each) {
    for (std::size_t i = 0; i + Width <= words.size(); i += Width) each(&words[i]);
}

}  // namespace

TraceRecord TraceRun::collect() {
    Impl& s = *impl_;
    const tr::Run& r = *s.run;
    s.sync_governor();
    TraceRecord rec;
    rec.insn_count = r.insn_count;
    rec.truncated = r.truncated;
    rec.governed = r.governed;
    rec.path = r.path;
    for (std::size_t i = 0; i < r.mn_addr.size(); ++i) {   // (what settle took back left out)
        if (!r.mn_dead[i]) rec.mnemonics[r.mn_addr[i]] = *r.mn_text[i];
    }
    for (const tr::Call& c : r.calls) {
        CallRecord cr;
        cr.pc = c.pc;
        if (c.has_target) cr.target = c.target;
        cr.into_func = c.into_func;
        if (c.state == 1) {
            cr.resolved_target = c.resolved;
            cr.external = c.external;
        } else if (c.state == 2) {
            cr.resolved_target = c.resolved;
            cr.external = true;
            StubbedCall stub;
            stub.api = s.api_text(c.api);
            if (c.has_ret_sentinel) stub.ret_sentinel = c.ret_sentinel;
            cr.stub = std::move(stub);
        }
        if (c.has_args) {
            CallArgs a;
            for (int k = 0; k < 6; ++k) a.stack[k] = c.args[k];
            a.ecx = c.ecx;
            a.edx = c.edx;
            cr.args = a;
        }
        if (c.has_argc) cr.argc = c.argc;
        rec.calls.push_back(std::move(cr));
    }
    for_rows<CBT_MEM_WORDS>(r.reads_rec, [&](const std::uint64_t* w) {
        rec.mem_reads.push_back({w[0], w[1], w[2], w[4] ? std::nullopt : std::optional<std::uint64_t>(w[3]), w[5]});
    });
    if (r.lean) {
        for_rows<CBT_LEAN_WORDS>(r.writes_rec, [&](const std::uint64_t* w) { rec.lean_writes.push_back({w[0], w[1], w[2], w[3]}); });
        for (std::size_t i = 0; i < r.pages0_base.size(); ++i) {
            const std::uint8_t* page = r.pages0_data.data() + i * kPage;
            rec.pages0[r.pages0_base[i]] = Bytes(page, page + kPage);
        }
    } else {
        for_rows<CBT_MEM_WORDS>(r.writes_rec, [&](const std::uint64_t* w) { rec.mem_writes.push_back({w[0], w[1], w[2], w[3], w[5], w[7]}); });
    }
    for_rows<CBT_LAZY_WORDS>(r.lazy, [&](const std::uint64_t* w) {
        CB_ASSERT(w[3] < 4, "a lazy map's access kind");
        rec.lazy_maps.push_back({w[0], w[1], w[2], static_cast<Access>(w[3]), w[4]});
    });
    if (r.memops >= 0) rec.memops = r.memops;
    if (r.writes_seen >= 0) rec.writes_seen = r.writes_seen;
    rec.dirty = r.dirty;
    if (r.stuck >= 0) rec.stuck = r.stuck;
    if (r.bogus >= 0) rec.bogus_stubs = r.bogus;
    rec.ran_into_zeros = r.ran_into_zeros;
    for (std::int64_t d : r.deps) rec.api_deps.push_back(s.api_text(d));
    if (r.api_calls_set) {
        std::vector<ApiCall> seq;
        const std::vector<std::int64_t>& words = r.api_calls;          // code, argc (-1 unknown), argc arguments ...
        for (std::size_t i = 0; i + 1 < words.size();) {
            ApiCall call;
            call.api = s.api_text(words[i]);
            const std::int64_t argc = words[i + 1];
            if (argc >= 0) {
                const std::size_t end = std::min(words.size(), i + 2 + static_cast<std::size_t>(argc));
                call.args = std::vector<std::int64_t>(words.begin() + static_cast<std::ptrdiff_t>(i + 2), words.begin() + static_cast<std::ptrdiff_t>(end));
            }
            seq.push_back(std::move(call));
            i += 2 + (argc >= 0 ? static_cast<std::size_t>(argc) : 0);
        }
        rec.api_calls = std::move(seq);
    }
    if (r.stubbed >= 0) rec.stubbed_externals = r.stubbed;
    rec.vxd_services = r.vxd;
    rec.watched.reserve(r.watched.size());
    for (const std::uint64_t place : r.watched) rec.watched.push_back({place >> 8, (place >> 8) + (place & 0xFF)});
    if (r.branches) {
        for_rows<CBT_BRANCH_WORDS>(r.branch_log, [&](const std::uint64_t* w) {
            BranchEntry entry{w[0], w[1] != 0, std::nullopt};
            if (w[2]) {
                CB_ASSERT(w[3] < 9, "a branch compare's mnemonic");
                BranchCompare c;
                c.op = static_cast<CompareOp>(w[3]);
                c.size = w[4];
                c.a = w[5];
                c.b = w[6];
                if (w[7]) c.at_a = w[8];
                if (w[9]) c.at_b = w[10];
                entry.compare = c;
            }
            rec.branches.push_back(std::move(entry));
        });
    }
    return rec;
}

}  // namespace cb::emulate::native_trace
