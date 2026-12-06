// java/port.hpp -- `codebreaker java port <input> [--platform pc|xbox360]`: a whole Java program to a C++ project from one Run.
//
// One input, whatever a person has at hand:
//     a Java source folder           (.java files under it)                 converted as it is
//     a decompiled game folder       (jars/, src/, resources/ ... under it) its source, jar, sounds and language file found by project_scan
//     a project's workspace           (the folder or any folder inside it, as a project that builds one recognises it: see Recogniser) its whole
//                                    source, jar, libraries, version and entry class
//     a source .jar                  (.java entries)                        unpacked, then converted
//     a game .jar                    (classes only)                         decompiled first (its version read from the file name, by the project)
// and one choice: PC (OpenGL/SDL, a CMake project) or Xbox 360 (a Visual Studio solution with the platform config, Content, the XACT audio banks and
// the achievements). The steps are chained by the `port` tool (java/tools.cpp); this module is the part that decides, with no side effect but the
// unpacking of a source jar, so the decisions are tested on their own (port_test.cpp).
//
//     const port::Plan p = port::plan("C:/Games/a1.2.6.jar", port::Platform::Xbox360);
//     // p.kind == ClassJar, p.version == "a1.2.6" (with a project's recogniser), p.root == "C:/Games/a1.2.6-converted", p.project == p.root / "a1_2_6"
#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "java/console/project_scan.hpp"

namespace cb::java::port {

enum class Platform { Pc, Xbox360 };

// "pc", "pc_opengl", "xbox360", "xbox 360", "360" (any case); nullopt for anything else.
std::optional<Platform> parse_platform(std::string_view text);
// The transpiler's platform id: "pc_opengl" or "xbox360".
std::string_view platform_id(Platform platform);
std::string_view platform_title(Platform platform);   // "PC" or "Xbox 360"

enum class SourceKind { JavaTree, GameFolder, ProjectWorkspace, SourceJar, ClassJar, Unknown };
// How an input of this kind is called ("a Java source folder"); a ProjectWorkspace is called what the project that recognised it says (Plan::title).
std::string_view kind_title(SourceKind kind);

// A workspace a project recognises: the folder a program was set up and decompiled in, with every part of it resolved.
struct Workspace {
    std::filesystem::path root;                        // the workspace's root
    std::filesystem::path project;                     // the program's own folder in it
    std::filesystem::path java_src;                    // the source root (the packages are below it)
    std::size_t java_files = 0;                        // the .java files under java_src
    std::optional<std::filesystem::path> jar;          // the program's jar: its textures and resources become Content
    std::vector<std::filesystem::path> libraries;      // the jars the source is built against (the front end's classpath)
    std::string entry_class;                           // the program's entry in the source ("a.b.MainApplet")
    std::string version;                               // the version it was set up with (it picks the target profile)
    // The project's words for it, shown to the person: how the input is called ("a Foo workspace"), what the Convert page says it is
    // ("Foo workspace (Foo 1.2, 2 Java files)"), and what a finished conversion of it says ("Converted the whole Foo workspace (Foo 1.2): 2 Java files").
    std::string title, what, converted;
};

// What a project says about the input it recognises. Every part is empty for a build with no project: then no folder is a workspace, no jar's name
// holds a version, and the steps name no program.
struct Recogniser {
    // The workspace `dropped` is in (a folder, or the folder of a file), none when it is in none.
    std::function<std::optional<Workspace>(const std::filesystem::path& dropped)> workspace;
    // The version id in a jar's file stem; "" when it has none.
    std::function<std::string(std::string_view stem)> version_from_name;
    // The step that makes the Java source of a version.
    std::function<std::string(std::string_view version)> decompile_step;
    // The program's name in the messages about a jar whose version is not known (for example "which Game version to decompile"); "program" when empty.
    std::string program;
    // The parts of the program's folders the scan looks for by name.
    console::project_scan::Hints scan;
};

struct Plan {
    SourceKind kind = SourceKind::Unknown;
    Platform platform = Platform::Pc;
    std::filesystem::path input;                       // absolute
    std::optional<std::filesystem::path> java_src;     // the source root, when the input already has one
    std::optional<std::filesystem::path> jar;          // the game's jar: its textures and resources become Content
    std::optional<std::filesystem::path> resources;    // the .ogg sound tree
    std::optional<std::filesystem::path> lang;         // a language file (achievement names)
    std::string version;                               // ClassJar: the version to decompile ("" when the name does not say);
                                                       // ProjectWorkspace: the version it was set up with (it picks the target profile)
    std::optional<std::filesystem::path> workspace;    // ProjectWorkspace: the workspace's root
    std::vector<std::filesystem::path> libraries;      // ProjectWorkspace: the jars the source is built against (the front end's classpath)
    std::string entry_class;                           // ProjectWorkspace: the program's entry class in the source
    std::size_t java_files = 0;                        // ProjectWorkspace: the .java files of the source root
    std::string title, what, converted;                // ProjectWorkspace: the project's words for it (Workspace::title, what, converted)
    std::string name;                                  // the project's name: an identifier made from the input's name
    std::filesystem::path root;                        // the solution folder: <input's folder>/<input's stem>-converted
    std::filesystem::path project;                     // root / name: the converted source and its project
    std::vector<std::string> steps;                    // what the run will do, in order, in plain words
    std::string problem;                               // not empty: the run cannot start, and why
};

// The plan for `input`. `out_root` replaces the default solution folder; `recogniser`: what the projects of the build say about their own inputs.
Plan plan(const std::filesystem::path& input, Platform platform, const std::optional<std::filesystem::path>& out_root = std::nullopt,
          const Recogniser& recogniser = {});

// The kind of input the plan found, in words (a project's workspace by the project's name for it).
std::string kind_title(const Plan& plan);

// A step's share of the run (Plan::steps' words), for the progress bar: the build is most of it (60), a decompile 30, the conversion 15, the
// audio banks 8, anything else 3, unpacking 2. Equal slices put the bar at the half while the build had barely begun.
double step_weight(std::string_view step);

// An identifier for a project from a file or folder name: letters, digits and '_' (others become '_'), never starting with a digit.
std::string project_name(std::string_view stem);

// How many entries of the jar are Java source (.java) and how many are classes.
struct JarCounts {
    std::size_t java = 0, classes = 0;
};
JarCounts count_jar(const std::filesystem::path& jar);

// Writes every .java entry of the jar under `dest` (its package folders kept); returns how many.
std::size_t extract_java_sources(const std::filesystem::path& jar, const std::filesystem::path& dest);

}  // namespace cb::java::port
