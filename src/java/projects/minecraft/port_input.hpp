// java/projects/minecraft/port_input.hpp -- what `port` knows of Minecraft's own kinds of input.
//
// `port::plan` (java/port.hpp) is told by each project which folders are its workspaces, how a jar's name holds a version and what the step that
// decompiles a version is called. For Minecraft: a workspace (options.cfg, conf/, libraries/, minecraft/src ...: workspace.hpp), versions like
// "a1.2.6" or "in-20100213", "Decompile Minecraft a1.2.6 to Java".
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "java/port.hpp"

namespace cb::java::projects::minecraft {

// A Minecraft version id in a jar's file stem ("a1.2.6", "minecraft-b1.7.3", "c0.30_01c", "inf-20100618", "1.2.5"); "" when there is none.
std::string version_from_name(std::string_view stem);

// The Minecraft workspace `dropped` is in (a folder, or the folder of a file), with its words for it; none when it is in none.
std::optional<port::Workspace> recognise_workspace(const std::filesystem::path& dropped);

// All of it for `port::plan`: the workspace, the version in a jar's name, the decompile step, the program's name and the jar and sound folder names
// the scan prefers (deobfuscated.jar, minecraft.jar; newsound, newmusic).
port::Recogniser recogniser();

}  // namespace cb::java::projects::minecraft
