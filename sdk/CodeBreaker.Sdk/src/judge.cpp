// sdk/judge.cpp -- judge.h over the one judge (engine::pipeline::judge: what `check` runs), its verdicts kept with the binary.
#include <array>
#include <cstddef>
#include <format>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "base/config.hpp"
#include "cb/judge.h"
#include "core/error.hpp"
#include "core/text.hpp"
#include "engine/pipeline.hpp"
#include "sdk/runtime.hpp"
#include "store/verdicts.hpp"
#include "verify/reconstruct.hpp"

namespace cb::sdk_impl {

// What the judge said of a binary, as the records judge.h gives out (they point into it).
struct Judged {
    engine::pipeline::Judging judging;
    std::vector<cb_verdict> verdicts;          // one per judging.functions
    std::map<std::string, std::size_t> by_key;  // a verdict by its function's key
    cb_judge_info info{};
};

namespace {

namespace pl = engine::pipeline;

cb_status judge_options_check(std::string_view call, const cb_judge_options* options) {
    if (options == nullptr) return CB_OK;
    if (options->struct_size != sizeof(cb_judge_options))
        return fail(CB_ERROR_INVALID_ARGUMENT, call,
                    std::format("options.struct_size is {}, this library takes {}: make the options with CB_JUDGE_OPTIONS_INIT", options->struct_size,
                                sizeof(cb_judge_options)));
    return Work::check(call, options->work);
}

cb_verdict_class class_of(store::Class c) {
    switch (c) {
        case store::Class::Verified: return CB_VERDICT_VERIFIED;
        case store::Class::Weak: return CB_VERDICT_WEAK;
        case store::Class::Identified: return CB_VERDICT_IDENTIFIED;
        case store::Class::Unverified: return CB_VERDICT_UNVERIFIED;
        case store::Class::NotJudged: return CB_VERDICT_NOT_JUDGED;
        case store::Class::NoCompile: return CB_VERDICT_NO_COMPILE;
        case store::Class::NoSource: return CB_VERDICT_NO_SOURCE;
    }
    return CB_VERDICT_NO_SOURCE;
}

const char* judge_step_name(verify::reconstruct::Step step) {
    switch (step) {
        case verify::reconstruct::Step::Preparing: return "prepare";
        case verify::reconstruct::Step::Building: return "build";
        case verify::reconstruct::Step::Judging: return "judge";
    }
    return "judge";
}

// The records of a judging, made once.
std::shared_ptr<Judged> judged_of(pl::Judging judging) {
    auto out = std::make_shared<Judged>();
    out->judging = std::move(judging);
    const verify::reconstruct::Outcome& o = out->judging.outcome;
    out->info.lane = out->judging.lane.c_str();
    out->info.functions = o.functions;
    out->info.judged = o.judged;
    out->info.kept = o.kept;
    for (const auto& [cls, count] : o.scores) out->info.by_class[class_of(cls)] += static_cast<std::size_t>(count);
    out->verdicts.reserve(out->judging.functions.size());
    for (const pl::JudgedFunction& f : out->judging.functions) {
        const store::Class cls = f.classification.cls;
        out->by_key.emplace(text::lower(f.key), out->verdicts.size());
        out->verdicts.push_back(cb_verdict{static_cast<uint32_t>(class_of(cls)), store::word(cls).data(), f.reason.c_str(), f.name.c_str(), f.key.c_str()});
    }
    return out;
}

// The binary judged (once per handle): CB_OK with b.judged set, or the status that says why not.
cb_status judge_binary(std::string_view call, cb_binary& b, const cb_judge_options* options) {
    if (b.judged) return CB_OK;
    Work work(options != nullptr ? options->work : nullptr);
    if (work.stopped()) return work.cancelled(call, "nothing was started");
    std::mutex telling;   // (the judge tells from its threads: one at a time)
    pl::JudgeSteps steps;
    if (options != nullptr && options->work != nullptr) {
        steps.progress = [&](verify::reconstruct::Step step, std::size_t done, std::size_t total) {
            const std::lock_guard hold(telling);
            work.tell(judge_step_name(step), done, total);
        };
        steps.stop = [&] {
            const std::lock_guard hold(telling);
            return work.stopped();
        };
    }
    const pl::Environment environment{.config = config::Config::load(data_root()), .corpus = nullptr, .workers = false};
    pl::Judging judging;
    try {
        judging = pl::judge(environment, on_disk(b), steps);
    } catch (const verify::reconstruct::Stopped&) {
        return work.cancelled(call, "what was judged is kept in the state folder: asking again goes on from there");
    }
    if (!judging.judged)
        return fail(judging.lane.empty() ? CB_ERROR_UNSUPPORTED : CB_ERROR_NOT_FOUND, call,
                    judging.lane.empty() ? std::format("{}: {}", b.path, judging.why_not)
                                         : std::format("{}: {} (the {} lane; with CB_OWN_FRONT=0, set CB_OPENWATCOM to the OpenWatcom folder)", b.path,
                                                       judging.why_not, judging.lane));
    b.judged = judged_of(std::move(judging));
    return CB_OK;
}

// A function's key as the lane files it: its address in lower-case hex.
std::string judge_key(const cb_function& f) {
    if (f.address.style == CB_ADDRESS_LINEAR) return std::format("{:x}", f.address.offset);
    return std::format("{}:{:04x}", f.address.segment, f.address.offset);
}

}  // namespace
}  // namespace cb::sdk_impl

using namespace cb::sdk_impl;

extern "C" {

cb_status cb_module_judge(cb_binary* binary, const cb_judge_options* options, cb_judge_info* info) {
    return guarded("cb_module_judge", [&]() -> cb_status {
        if (const cb_status s = require_init("cb_module_judge"); s != CB_OK) return s;
        if (binary == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_module_judge", "the binary is NULL");
        if (const cb_status s = judge_options_check("cb_module_judge", options); s != CB_OK) return s;
        std::lock_guard hold(decompile_lock());
        if (const cb_status s = judge_binary("cb_module_judge", *binary, options); s != CB_OK) return s;
        if (info != nullptr) *info = binary->judged->info;
        return CB_OK;
    });
}

cb_status cb_function_verdict(const cb_function* function, const cb_judge_options* options, cb_verdict* out) {
    return guarded("cb_function_verdict", [&]() -> cb_status {
        if (const cb_status s = require_init("cb_function_verdict"); s != CB_OK) return s;
        if (function == nullptr || out == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_function_verdict", "the function or the out verdict is NULL");
        if (const cb_status s = judge_options_check("cb_function_verdict", options); s != CB_OK) return s;
        cb_binary& b = *function->owner;
        std::lock_guard hold(decompile_lock());
        if (const cb_status s = judge_binary("cb_function_verdict", b, options); s != CB_OK) return s;
        const Judged& j = *b.judged;
        auto at = j.by_key.find(judge_key(*function));
        if (at == j.by_key.end()) {   // (else by the name the lane built it by)
            for (std::size_t i = 0; i < j.judging.functions.size() && at == j.by_key.end(); ++i)
                if (!function->name.empty() && j.judging.functions[i].name == function->name) at = j.by_key.find(cb::text::lower(j.judging.functions[i].key));
        }
        if (at == j.by_key.end())
            return fail(CB_ERROR_NOT_FOUND, "cb_function_verdict",
                        std::format("{}: the {} judge has no verdict for {} at {} (it judges {} functions of the module; is this one of them?)", b.path,
                                    j.judging.lane, function->name, judge_key(*function), j.verdicts.size()));
        *out = j.verdicts[at->second];
        return CB_OK;
    });
}

}  // extern "C"
