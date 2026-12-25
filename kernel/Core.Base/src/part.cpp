// base/part.cpp -- see base/part.hpp.
#include "base/part.hpp"

#include <utility>
#include <vector>

namespace cb::parts {

void Commands::later(std::string name, std::function<cli::Command()> make) {
    set(name, [name, make = std::move(make)](std::span<const std::string> args) -> int {
        std::vector<std::string> line{name};
        line.insert(line.end(), args.begin(), args.end());
        return cli::Cli("codebreaker", {make()}).run(line);
    });
}

void Commands::later_runner(std::string name, std::function<Runner()> make) {
    set(name, [make = std::move(make)](std::span<const std::string> args) -> int { return make()(args); });
}

}  // namespace cb::parts
