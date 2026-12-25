// Tests of the parts that introduce themselves (app/parts.hpp, base/part.hpp): the build finds them, each gives a runner for every command it
// describes, and each answers for its own files only.
#include "app/parts.hpp"

#include <algorithm>
#include <set>
#include <string>

#include "base/config.hpp"
#include "base/corpus.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"

using namespace cb;

namespace {

// What a part hands over, by name.
class Taken final : public parts::Commands {
public:
    using Commands::set;
    void set(std::string_view name, Runner) override { names.insert(std::string(name)); }
    void set(cli::Command command) override { names.insert(command.name); }
    std::set<std::string> names;
};

const parts::Part* pt_part(std::string_view name) {
    const auto all = app::parts();
    const auto it = std::find_if(all.begin(), all.end(), [&](const parts::Part* p) { return p->name == name; });
    return it == all.end() ? nullptr : *it;
}

}  // namespace

CB_TEST("app.parts.each_part_gives_a_runner_for_every_command_it_describes_and_describes_every_one_it_gives", [] {
    const parts::Surroundings around{config::current(), std::make_shared<base::Corpus>(config::current().products(), base::standard_probes())};
    CB_CHECK(app::parts().size() >= 19);
    for (const parts::Part* part : app::parts()) {
        Taken taken;
        part->introduce(taken, around);
        std::set<std::string> described;
        for (const parts::CommandDoc& d : part->docs) described.insert(std::string(d.name));
        CB_CHECK_EQ(taken.names.size(), described.size());
        CB_CHECK(taken.names == described);
    }
});

CB_TEST("app.parts.a_part_answers_for_its_own_files_only", [] {
    const fs::ScopedTempDir work{"cb_parts"};
    const std::filesystem::path title = work.path() / "default.xex", text = work.path() / "notes.txt";
    fs::write_text(title, "XEX2 and nothing else");
    fs::write_text(text, "words");
    const parts::Part* recompile = pt_part("Recompile");
    CB_CHECK(recompile != nullptr && recompile->claim == nullptr && recompile->claim_last != nullptr);
    const auto plan = recompile->claim_last({title, "original", {}});
    CB_CHECK(plan && plan->route && plan->route->name == "xbox360-project" && plan->what == "Xbox 360 game");
    CB_CHECK_EQ(recompile->claim_last({title, "original", "Xbox 360 executable"})->what, std::string("Xbox 360 executable"));
    for (const parts::Part* part : app::parts())
        for (const auto claim : {part->claim, part->claim_last})
            CB_CHECK(claim == nullptr || !claim({text, "original", {}}));
});
