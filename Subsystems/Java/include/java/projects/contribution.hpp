// java/projects/contribution.hpp -- what a project adds to the `java` command, and the one place the projects of this build are named.
//
// The command's own tools know no program: where a program has behaviour of its own (a tool only it needs, an option that names it, a way to
// make its Java source from an id, the sounds it plays, the steps of `port` for its kind of input) the project says so here, and the command
// asks the Contribution. A build with no project carries an empty one and the command is the generic one.
//
//     const projects::Contribution c = projects::builtin_contribution(data);   // the projects this build has
//     run::Tools tools;
//     tools.project_tools = c.tools;                                            // listed where each says
//     tools.project_options = c.options;
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/error.hpp"
#include "java/console/xact.hpp"
#include "translate/java/paths.hpp"
#include "java/port.hpp"
#include "java/profiles/package.hpp"
#include "java/projects/package.hpp"
#include "java/run.hpp"

namespace cb::java::projects {

// A project could not make the program's Java source (a version it does not know, a download or a step that failed). The message is for the user.
class SourceError : public Error {
public:
    using Error::Error;
    CB_ERROR_BOILERPLATE(SourceError)
};

// Make the Java source of a program from an id (a decompile): `convert --<option> ID OUT`, and the first step of `port` for a jar.
struct SourceMaker {
    std::string option;             // the project option (run::ToolOption::key) that names the id
    std::string workspace_option;   // the tool option that names the folder the work is done in (default <out_dir>/_decompiled)
    // The line that says what is being made, for `convert` ("Decompiling <program> <id> ...") and the title of the step in `port`.
    std::function<std::string(std::string_view id)> announce;
    std::function<std::string(std::string_view id)> step_title;
    // The folder of the Java source. SourceError on any failure. `on_output`: each progress line.
    std::function<std::filesystem::path(std::string_view id, const std::filesystem::path& workspace,
                                        const std::function<void(std::string_view)>& on_output)> make;
};

// What `port` asks a project that recognises its own kind of input (the source of `port::Plan`). Each one is none for a project that has no such input.
struct PortHooks {
    // What the project says about the input it recognises (its workspace, the version in a jar's name, the step that decompiles): the plan reads it.
    port::Recogniser recogniser;
    // Lines about the input, printed before the steps ("workspace: ...", "libraries: ..."); the libraries it puts in `libraries` are the front end's classpath.
    std::function<std::vector<std::string>(const port::Plan& plan)> describe;
    // The Java source made right for the conversion (a repaired copy), or `java_dir` as it is; each line it says goes to `say`.
    std::function<std::filesystem::path(const port::Plan& plan, const std::filesystem::path& java_dir, const std::function<void(std::string_view)>& say)> repair_source;
    // After the game's assets are copied into the project: what else of the input the converted program needs in Content; each line goes to `say`.
    std::function<void(const port::Plan& plan, const std::filesystem::path& project, const std::function<void(std::string_view)>& say)> copy_resources;
    // The console's achievements of the converted program (the step of `port` that follows the audio): the line that says what was mapped; throws
    // when the step cannot be done (it is reported and skipped).
    std::function<std::string(const port::Plan& plan)> map_achievements;
};

struct Contribution {
    std::vector<run::Tool> tools;
    std::vector<run::ToolOption> options;
    std::optional<SourceMaker> source;
    PortHooks port;
    // The target profile an option names ("--edition ERA") for a standalone tool, by the project options given; none: the option names none.
    std::function<std::optional<std::string>(const ProjectOptions& given)> profile_of;
    // What a program plays, as XACT asks for it (the sound events and step-sound families its source mentions).
    std::function<console::xact::SoundDemand(const std::filesystem::path& java_dir)> sound_demand;
};

// What the projects of this build say about the inputs of `port` they recognise (the same as `builtin_contribution(data).port.recogniser`, without data).
port::Recogniser builtin_port_recogniser();

// The projects this build carries, registered with the profile set and the project set a conversion is made from. The one place that names them.
void install_builtin(profiles::ProfileSet& profiles, ProjectSet& projects, const JavaData& data);

// What they add to the command.
Contribution builtin_contribution(const JavaData& data);

}  // namespace cb::java::projects
