// engine/surroundings.hpp -- what reading a module needs, made when first asked: the corpus, the symbols' workbench, the corpus's modules (a
// 16-bit module's own tables) and the decompiler's surroundings.
//
//     engine::Surroundings s(config, corpus);
//     s.bench().ordinals();        // made on the first call
//
// The MCP server's context is one of these (ui/mcp_wiring.hpp), and so is the one a command line makes: the readers of a module (engine/code_reader.hpp)
// take the Surroundings, not the server. `lock()` is held while a part that is not thread-safe (the workbench, the images) is used.
#pragma once

#include <memory>
#include <mutex>

#include "base/config.hpp"
#include "base/corpus.hpp"
#include "decompile/environment.hpp"
#include "engine/lane_kit.hpp"
#include "naming/workbench.hpp"

namespace cb::engine {

class Surroundings {
public:
    Surroundings(const config::Config& config, const base::Corpus& corpus) : config_(&config), corpus_(&corpus) {}
    virtual ~Surroundings() = default;

    const config::Config& config() const { return *config_; }
    const base::Corpus& corpus() const { return *corpus_; }
    // The symbols' workbench: the names of a module, the runtime libraries it holds, the ordinals' names, the body store.
    naming::Workbench& bench();
    // The corpus's modules as the symbol readers ask for them (the names a 16-bit module's own tables give its exports).
    decompile::environment::CorpusModules& modules();
    // The decompiler and what it reads (its own knowledge base, cache and surroundings).
    LaneKit& kit();
    // Held while a part that is not thread-safe is used (the workbench, the images).
    std::mutex& lock() { return lock_; }

private:
    const config::Config* config_;
    const base::Corpus* corpus_;
    std::mutex lock_, make_;
    std::unique_ptr<naming::Workbench> bench_;
    std::unique_ptr<LaneKit> kit_;
    std::unique_ptr<decompile::environment::CorpusModules> modules_;
};

}  // namespace cb::engine
