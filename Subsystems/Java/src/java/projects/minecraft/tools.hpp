// java/projects/minecraft/tools.hpp -- what the Minecraft project adds to `codebreaker java`.
//
// Eight tools only Minecraft needs (decompile, achievements, and the rewrites and marks of the written program: sound-fix, controller-nav, render-fix,
// applet-ping, ui-mark, keybind-mark), the options that name its eras and versions (--edition, --mc-version, --mc-workspace), the way its Java source
// is made from a version id, the sounds its source plays, and what `port` does with a Minecraft workspace. The command asks the Contribution
// (java/projects/contribution.hpp); nothing outside this folder names the game.
#pragma once

#include "translate/java/paths.hpp"
#include "java/projects/contribution.hpp"

namespace cb::java::projects::minecraft {

Contribution contribution(const JavaData& data);

}  // namespace cb::java::projects::minecraft
