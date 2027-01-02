// imports.cc -- the stand-in for an import entered (hook_code's EXTERNAL-LANDING STUB).
//
// Reaching an import's sentinel (by `call [iat]` or `jmp [iat]`), or a landing pad a pretend
// object's pointers aim at, returns to the caller as the import would: its arguments taken off
// (as many as its signature says -- the host is asked, the one call back during a run -- else as
// many as the call site pushed when its caller does not take them off), what it gives back
// through a pointer given, EAX the stand-in's value; and the call is recorded with its arguments.
#include <algorithm>

#include "emulate/native_trace.hpp"
#include "emulate/tracer/run.hpp"

namespace cb::emulate::tracer {

// (the hooks do not see what the host writes)
static void log_given(Run *r, uint64_t address, const uint8_t *bytes, size_t n) {
    for (size_t i = 0; r->stack_log && i < n; i += 4)
        if (r->stack_log->stack.lo <= address + i && address + i < r->stack_log->stack.hi)
            r->stack_log->add({native_trace::StackLog::Kind::Given, 4, 0, address + i, little(bytes + i, 4)});
}

// (and what tells that a run never ends sees what is in the stack, not what is given elsewhere)
static void count_given(const Run *r, uint32_t p, int64_t &counter) {
    if (p < r->quiet_lo || p >= r->quiet_hi)
        counter++;
}

// The coprocessor's stack without the number on its top; an empty one stays as it is.
static void pop_number(uc_engine *uc) {
    const uint32_t status = uint32_t(reg(uc, UC_X86_REG_FPSW)) & 0xFFFF, tags = uint32_t(reg(uc, UC_X86_REG_FPTAG)) & 0xFFFF;
    const uint32_t top = status >> 11 & 7, empty = 3u << (2 * top);
    if ((tags & empty) == empty)
        return;
    set_reg(uc, UC_X86_REG_FPTAG, tags | empty);
    set_reg(uc, UC_X86_REG_FPSW, (status & ~0x3800u) | ((top + 1) & 7) << 11);
}

// What the host says of an import: [argument count or -1, n, n times (argument, value given back through it)]. Asked once per import per run: the answer is a
// lookup (the signature's count, the declared out-parameters), the same each time it is asked. Nothing: the host failed.
static const std::vector<int64_t> *answer_of(Run *r, int64_t hit) {
    if (const auto known = r->answers.find(hit); known != r->answers.end())
        return &known->second;
    int64_t answer[2 + 2 * 64] = {0};
    if (r->resolver(int32_t(hit), answer, 64))
        return nullptr;
    const int64_t n = answer[1] < 0 ? 0 : (answer[1] > 64 ? 64 : answer[1]);
    return &r->answers.emplace(hit, std::vector<int64_t>(answer, answer + 2 + 2 * n)).first->second;
}

// Whether the `given` bytes pushed before an import that takes none are for the import called next: `push 5 arguments / call [GetThreadLocale] / push eax /
// call [CompareStringA]`, which takes six (COMCTL32's BFEFB574).
static bool given_to_the_next(Run *r, uint32_t ret, int64_t given) {
    const NextCall next = next_call(r, ret);
    uint32_t to = next.place;
    if (!next.found || given == 0 || (next.slot && !read32(r->uc, next.place, to)))
        return false;
    const int64_t *const place = r->place_of(to);
    const std::vector<int64_t> *const answer = place ? answer_of(r, *place) : nullptr;
    const int64_t takes = answer ? 4 * (*answer)[0] : 0;
    return takes > next.pushed && takes - next.pushed <= given;
}

int stand_in(Run *r, uint64_t address, int64_t hit) {
    uc_engine *uc = r->uc;
    bool callback = hit < 0;                   // a landing pad: CALLBACK!k
    bool seen = false;
    for (int64_t d : r->deps)
        seen = seen || d == hit;
    if (!seen)
        r->deps.push_back(hit);

    bool argc_known = false;
    int64_t argc = 0;
    int64_t answer[2 + 2 * 64] = {0};
    const bool by_call = callback || (r->pad_count && r->counted_by_call && r->counted_by_call(hit));   // (each call has its own count)
    if (by_call) {
        r->counted_calls++;
        argc_known = true;
    } else if (r->resolver) {
        const std::vector<int64_t> *const told = answer_of(r, hit);
        if (!told) {
            r->hook_error = 1;                 // the host failed: stop, and it reports after the run
            r->stop();
            return 2;
        }
        std::copy(told->begin(), told->end(), answer);
        argc_known = answer[0] >= 0;
        argc = argc_known ? answer[0] : 0;
    }
    int64_t cleanup = argc_known ? 4 * argc : r->stub_cleanup;
    const bool on_numbers = !callback && r->on_number_stack && r->on_number_stack(hit);
    int64_t left = 0;                          // the dwords a call was given that its caller takes off
    const bool leaves = !by_call && r->leaves_arguments && r->leaves_arguments(hit);
    if ((!argc_known || argc == 0) && leaves)
        cleanup = 0;
    if ((!argc_known || argc == 0) && !on_numbers && !leaves) {
        // what the call site pushed, when its caller does not take it off (_callee_pops)
        uint32_t ret;
        if (read32(uc, reg(uc, UC_X86_REG_ESP), ret)) {
            const int64_t told = by_call && r->pad_count ? r->pad_count(ret, callback ? -hit - 1 : -1) : -1;
            left = callback && told < -1 ? -1 - told : 0;
            int64_t pops = told < -1 ? 0 : told >= 0 ? 4 * told : callee_pops(r, ret, argc_known && !by_call);
            if (argc_known && !by_call && r->resolver && pops && given_to_the_next(r, ret, pops))
                pops = 0;
            if (pops || told != -1)
                cleanup = pops;
        }
    }

    if (by_call)                               // what it takes off is what it was given
        argc = left ? left : cleanup / 4;

    uint64_t esp_now = reg(uc, UC_X86_REG_ESP);
    uint32_t ret_addr;
    if (!read32(uc, esp_now, ret_addr))
        return 1;                              //
    set_reg(uc, UC_X86_REG_ESP, (esp_now + 4 + uint64_t(cleanup)) & 0xFFFFFFFFull);
    // every import entered, in order, with the arguments its signature says it takes
    r->api_calls_set = true;
    if (r->napi_calls < MAX_CALLS) {
        std::vector<int64_t> row = {left ? hit - Run::LEFT : hit, argc_known ? argc : -1};
        if (argc_known) {
            for (int64_t i = 0; i < argc; i++) {
                uint32_t a;
                if (!read32(uc, esp_now + 4 + 4 * uint64_t(i), a))
                    return 1;
                row.push_back(a);
            }
        }
        r->api_calls.insert(r->api_calls.end(), row.begin(), row.end());
        r->napi_calls++;
        if (r->stack_log)
            r->stack_log->add({native_trace::StackLog::Kind::Import, 0, 0, esp_now, 0});
    }
    // what the API gives back through a pointer: a handle by its place, or a number (0)
    if (argc_known && argc && !callback) {
        int64_t nouts = answer[1];
        for (int64_t k = 0; k < nouts && k < 64; k++) {
            int64_t i = answer[2 + 2 * k], given = answer[3 + 2 * k];
            if (i >= argc)
                continue;
            uint32_t p;
            if (!read32(uc, esp_now + 4 + 4 * uint64_t(i), p))
                return 1;
            if (p) {
                uint64_t v = given >= 0 ? uint64_t(given) : OUT_HANDLE + 4 * uint64_t(i);
                if (v <= 0xFFFFFFFFull) {
                    uint8_t b[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)};
                    if (r->saving) {           // (no hook sees this write: what the page held is put back after the run all the same)
                        r->save_page(p & ~(PAGE - 1));
                        r->save_page((uint64_t(p) + 3) & ~(PAGE - 1));
                    }
                    if (ucl().mem_write(uc, p, b, 4) == UC_ERR_OK && r->shadow)
                        sh_written(r->shadow, p, 4);
                    log_given(r, p, b, 4);
                    count_given(r, p, r->given_by_host);
                }
            }
        }
    }
    int64_t nstub = r->stubbed < 0 ? 0 : r->stubbed;
    int64_t rv = r->unique ? int64_t(RETSENT_BASE) + nstub : r->stub_ret;
    const int64_t block = !callback && r->memory_of ? r->memory_of(hit) : -1;
    if (block >= 0)
        rv = block;
    int64_t turn = -1;                         // which of the answered calls it is
    if (!r->unique && block < 0 && (callback || !r->uncounted || !r->uncounted(hit))) {
        turn = r->counted++;
        if (turn < int64_t(r->in_order.size()))
            rv = r->in_order[size_t(turn)];
    }
    set_reg(uc, UC_X86_REG_EAX, uint64_t(rv) & 0xFFFFFFFFull);
    if (!callback && r->pops_a_number && r->pops_a_number(hit))
        pop_number(uc);
    if (!callback && r->long_number && r->long_number(hit)) {   // (else EDX keeps what the compiler happened to have there)
        set_reg(uc, UC_X86_REG_EDX, (rv & 0x80000000ll) != 0 ? 0xFFFFFFFFull : 0);
        if (r->shadow)
            sh_forget(r->shadow, "EDX");
    }
    set_reg(uc, UC_X86_REG_EIP, ret_addr);
    r->stubbed = nstub + 1;
    if (r->gives_back && turn >= 0 && turn < native_trace::kTurns) {
        const uint64_t above = esp_now + 4 + uint64_t(cleanup);   // (the caller's own: past what the call was given)
        for (int64_t i = 0; i < cleanup / 4 && i < native_trace::GivenBack::kArguments; i++) {
            bool declared = false;
            for (int64_t k = 0; !callback && k < answer[1] && k < 64; k++)
                declared = declared || answer[2 + 2 * k] == i;
            uint32_t p;
            if (declared || !read32(uc, esp_now + 4 + 4 * uint64_t(i), p) || p < above || uint64_t(p) + 4 > r->quiet_hi)
                continue;
            const auto [value, place] = r->gives_back(turn, i);
            if (r->saving) {
                r->save_page(p & ~(PAGE - 1));
                r->save_page((uint64_t(p) + 3) & ~(PAGE - 1));
            }
            const uint8_t b[4] = {uint8_t(value), uint8_t(value >> 8), uint8_t(value >> 16), uint8_t(value >> 24)};
            if (ucl().mem_write(uc, p, b, 4) == UC_ERR_OK && r->shadow)
                sh_given(r->shadow, p, value, place);
            log_given(r, p, b, 4);
        }
    }
    if (r->fills && !callback && turn >= 0) {
        for (int64_t i = 0; i < cleanup / 4 && i < native_trace::GivenBack::kArguments; i++) {
            const native_trace::Options::Filled filled = r->fills(hit, i);
            const int64_t words = std::min(filled.dwords, native_trace::Options::kFilled);
            uint32_t p;
            if (words <= 0 || !read32(uc, esp_now + 4 + 4 * uint64_t(i), p) || !p)
                continue;
            uint8_t b[4 * native_trace::Options::kFilled];
            for (int64_t w = 0; w < words; w++) {
                const uint32_t value = size_t(w) < filled.values.size() ? filled.values[size_t(w)] : native_trace::Options::fill_of(turn, w);
                for (int k = 0; k < 4; k++)
                    b[4 * w + k] = uint8_t(value >> (8 * k));
            }
            if (r->saving) {
                r->save_page(p & ~(PAGE - 1));
                r->save_page((uint64_t(p) + 4 * uint64_t(words) - 1) & ~(PAGE - 1));
            }
            if (ucl().mem_write(uc, p, b, size_t(4 * words)) == UC_ERR_OK && r->shadow)
                sh_written(r->shadow, p, 4 * words);
            log_given(r, p, b, size_t(4 * words));
            count_given(r, p, size_t(words) <= filled.values.size() ? r->given_by_host : r->given_by_turn);
        }
    }
    if (r->shadow)                             // (its result: an input of the run)
        sh_after_call(r->shadow, uc, !r->unique && block < 0, uint64_t(rv), false, 0, 0, nullptr, 2, 0, turn);
    if (r->pending >= 0) {                     // annotate the call record, if via CALL
        Call &cr = r->calls[size_t(r->pending)];
        cr.state = 2;
        cr.resolved = address;
        cr.external = true;
        cr.api = hit;
        cr.has_ret_sentinel = r->unique;
        cr.ret_sentinel = rv;
        uint32_t a[6];
        bool ok = true;
        for (int i = 0; i < 6 && ok; i++)
            ok = read32(uc, esp_now + 4 + 4 * i, a[i]);
        if (ok) {
            cr.has_args = true;
            for (int i = 0; i < 6; i++)
                cr.args[i] = a[i];
            cr.ecx = reg(uc, UC_X86_REG_ECX);
            cr.edx = reg(uc, UC_X86_REG_EDX);
        }
        if (argc_known) {
            cr.has_argc = true;
            cr.argc = argc;
        }
        r->pending = -1;
    }
    return 0;
}

}  // namespace cb::emulate::tracer
