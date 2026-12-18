#include <nlohmann/json.hpp>

#include "engine/surroundings.hpp"

namespace cb::engine {

naming::Workbench& Surroundings::bench() {
    std::lock_guard hold(make_);
    if (!bench_) {
        symbols::Environment environment;
        environment.corpus = corpus_;
        environment.config = config_;
        bench_ = std::make_unique<naming::Workbench>(environment);
    }
    return *bench_;
}

decompile::environment::CorpusModules& Surroundings::modules() {
    std::lock_guard hold(make_);
    if (!modules_) modules_ = std::make_unique<decompile::environment::CorpusModules>(*corpus_);
    return *modules_;
}

LaneKit& Surroundings::kit() {
    std::lock_guard hold(make_);
    if (!kit_) kit_ = std::make_unique<LaneKit>(*config_);
    return *kit_;
}

}  // namespace cb::engine
