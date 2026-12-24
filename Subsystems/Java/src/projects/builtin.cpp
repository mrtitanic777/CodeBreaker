// java/projects/builtin.cpp -- the projects this build carries: the one place that names them.
#include "java/projects/contribution.hpp"

#include "java/projects/minecraft/package.hpp"
#include "java/projects/minecraft/port_input.hpp"
#include "java/projects/minecraft/tools.hpp"

namespace cb::java::projects {

void install_builtin(profiles::ProfileSet& profiles, ProjectSet& projects, const JavaData& data) {
    minecraft::register_profiles(profiles);
    projects.add("minecraft", std::make_unique<minecraft::Minecraft>(data.path({"platform", "reference"}), data.path({"projects", "minecraft", "platform"})));
}

port::Recogniser builtin_port_recogniser() { return minecraft::recogniser(); }

Contribution builtin_contribution(const JavaData& data) {
    Contribution all;
    Contribution one = minecraft::contribution(data);
    for (run::Tool& t : one.tools) all.tools.push_back(std::move(t));
    for (run::ToolOption& o : one.options) all.options.push_back(std::move(o));
    if (one.source) all.source = std::move(one.source);
    all.port = std::move(one.port);
    all.profile_of = std::move(one.profile_of);
    all.sound_demand = std::move(one.sound_demand);
    return all;
}

}  // namespace cb::java::projects
