// engine/lane_kit_win16.cpp -- the 16-bit lane and its gate, wired (see lane_kit.hpp).
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "decompile/c_text.hpp"
#include "emulate/windows16.hpp"
#include "engine/lane_kit_internal.hpp"
#include "formats/ne.hpp"
#include "verify/lanes/win16.hpp"

namespace cb::engine {

namespace stdfs = std::filesystem;
using namespace kit_detail;

namespace kit_detail {

// The runner's surroundings: the models of Windows' functions and how many bytes of arguments each removes. The governor is the caller's.
template <class T>
static std::function<std::optional<T>(std::string_view)> remembered(std::function<std::optional<T>(std::string_view)> ask) {
    struct Memory {
        std::mutex lock;
        std::map<std::string, std::optional<T>, std::less<>> known;
    };
    return [ask = std::move(ask), memory = std::make_shared<Memory>()](std::string_view api) -> std::optional<T> {
        {
            const std::lock_guard<std::mutex> hold(memory->lock);
            if (const auto it = memory->known.find(api); it != memory->known.end()) return it->second;
        }
        std::optional<T> got = ask(api);   // (what it throws is not kept)
        const std::lock_guard<std::mutex> hold(memory->lock);
        return memory->known.emplace(std::string(api), std::move(got)).first->second;
    };
}

emulate::windows16::Environment win16_environment_of(knowledge::Knowledge& kb, ArgumentSizes& sizes, emulate::native_trace::Governor& governor,
                                                     const stdfs::path& original) {
    emulate::windows16::Environment env;
    env.governor = &governor;
    // (asked at every Windows call of every run, behind a lock all the check's threads share: 16 of them did the work of two. Neither changes while they
    // run, so each environment -- one thread's -- remembers what it was told)
    env.models = remembered<emulate::windows16::StubModel>(emulate::windows16::models_of(kb));
    env.argument_bytes = remembered<std::uint32_t>([&sizes, original](std::string_view api) { return sizes.win16_bytes_for(original, api); });
    if (sizes.before_windows3(original)) env.later_argument_bytes = remembered<std::uint32_t>([&sizes](std::string_view api) { return sizes.win16_bytes(api); });
    return env;
}

}  // namespace kit_detail

std::shared_ptr<const verify::lanes::Kind> LaneKit::win16_lane() {
    {
        std::lock_guard hold(impl_->lock);
        if (impl_->win16_) return impl_->win16_;
    }
    Impl& i = *impl_;
    ArgumentSizes& sizes = i.sizes();
    knowledge::Knowledge& kb = i.knowledge();
    emulate::pcode::LifterSet* lifters = i.lifters();

    verify::lanes::Win16LaneSpec spec;
    std::string options;
    for (const std::string& flag : build::functions::cflags16()) options += (options.empty() ? "" : " ") + flag;
    spec.compiler_options = options + build::functions::made_by() + build::functions::linked_by();
    spec.environment = [&kb, &sizes](emulate::native_trace::Governor& governor, const stdfs::path& original) { return win16_environment_of(kb, sizes, governor, original); };
    spec.lifters = lifters;
    if (const LaneMakers* makers = lane_makers()) makers->win16(*this, spec);
    auto lane = std::make_shared<verify::lanes::Win16Lane>(std::move(spec));
    std::lock_guard hold(impl_->lock);
    return impl_->win16_ = std::move(lane);
}

verify::gate16::Isolated16Spec LaneKit::isolated16_spec() {
    Impl& i = *impl_;
    i.need_windows_lists();
    knowledge::Knowledge& kb = i.knowledge();
    ArgumentSizes& sizes = i.sizes();
    verify::gate16::Isolated16Spec spec;
    spec.environment = [&kb, &sizes](emulate::native_trace::Governor& governor, const stdfs::path& original) { return win16_environment_of(kb, sizes, governor, original); };
    spec.lifters = i.lifters();
    spec.tables = [this](const stdfs::path& original) { return gate_tables(original); };
    return spec;
}

}  // namespace cb::engine
