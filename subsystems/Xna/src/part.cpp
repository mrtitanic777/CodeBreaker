// part.cpp -- what Xna brings to CodeBreaker: its commands and the files it understands (base/part.hpp).
// cb-unity: alone (a program without parts must not link in what this one needs)
#include <format>
#include <memory>

#include "base/config.hpp"
#include "base/part.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "formats/pe.hpp"
#include "xna/buildable.hpp"
#include "xna/command.hpp"
#include "xna/run.hpp"

namespace cb::parts {

namespace stdfs = std::filesystem;
using convert::NotConvertible;
using convert::Plan;
using convert::Compiled;
using convert::Reporter;
using convert::Route;
using convert::State;

namespace {

constexpr CommandDoc kDocs[] = {
    {"xna", "xna <package, folder or .exe> [--name N]", "an XNA game: C# of its assemblies (ILSpy) and its content as PNG/JSON"},
};

void introduce(Commands& commands, const Surroundings& around) {
    commands.set("xna", xna::command::runner(xna::command::Environment{around.config}));
}

// A .NET program: its C#, a project as ILSpy writes it, after de4dot when it was obfuscated.
Route dotnet_route() {
    Route route;
    route.name = "dotnet";
    route.stages = {State::Opening, State::Decompiling};
    auto program = std::make_shared<stdfs::path>();   // the assembly decompiled, for the Building stage
    route.build = [program](Reporter& r, const stdfs::path& out) {
        if (program->empty()) return;
        r.count(0, 1, "building the C# with the .NET SDK");
        const xna::buildable::Built built = xna::buildable::build(out, *program, out.parent_path() / (fs::to_text(out.filename()) + ".build"), out / "build");
        if (built.built)
            r.compiled({Compiled::State::Built, stdfs::path("build") / program->filename(),
                        "It was not run. To try it, put it in a copy of the original's folder: it needs the DLLs and content that are there."});
        else
            r.compiled({built.errors > 0 ? Compiled::State::Failed : Compiled::State::NotTried, {}, built.why_not + ". There is source code only, no program to run."});
        r.note(xna::buildable::summary(built));
        r.count(1, 1, xna::buildable::summary(built));
    };
    route.run = [program](Reporter& r, const stdfs::path& input, const stdfs::path& work) {
        const config::Config& config = config::current();
        r.enter(State::Opening);
        xna::run::Tools tools;
        const auto setting = [&config](std::string_view key) -> std::optional<stdfs::path> {
            const std::string value = config.text(key);
            if (value.empty()) return std::nullopt;
            return fs::from_text(value);
        };
        tools.ilspycmd = setting("ilspycmd");
        tools.de4dot = setting("de4dot");
        tools.checkout_root = config.checkout_root();
        tools.state = config.state();
        r.count(1, 1, fs::to_text(input.filename()));

        r.enter(State::Decompiling);
        r.count(0, 1, "ILSpy");
        const xna::run::Cleaned cleaned = xna::run::deobfuscated(input, tools);
        r.check();
        const stdfs::path references = work / xna::buildable::kReferencesFolder;
        const std::vector<stdfs::path> packed = xna::buildable::unpack_costura(cleaned.path, references);
        if (!packed.empty()) r.count(0, 1, std::format("{} assemblies unpacked from Costura", packed.size()));
        xna::run::decompile(cleaned.path, work, tools, packed.empty() ? std::nullopt : std::optional<stdfs::path>(references));
        r.check();
        std::size_t files = 0;
        std::error_code ec;
        for (stdfs::recursive_directory_iterator it(work, ec), end; !ec && it != end; it.increment(ec))
            if (text::lower(fs::to_text(it->path().extension())) == ".cs") ++files;
        if (files == 0) throw NotConvertible("ILSpy wrote no C# for this .NET program.");
        r.count(1, 1, std::format("{} C# files{}", files, cleaned.obfuscator ? " (cleaned of " + *cleaned.obfuscator + " first)" : ""));
        const xna::buildable::Changes changes = xna::buildable::make_buildable(work, cleaned.path);
        if (changes.stream_resources + changes.references_added + changes.hint_paths > 0 || changes.sdk_renamed)
            r.note(std::format("Made to build: {} assemblies unpacked from Costura, {} stream resources as files, {} references added.", packed.size(),
                               changes.stream_resources, changes.references_added));
        *program = cleaned.path;
    };
    return route;
}

// (Its code is the CLR's, whatever processor the header names.)
std::optional<Plan> claim(const convert::File& file) {
    std::error_code ec;
    if (!stdfs::is_regular_file(file.path, ec) || !formats::pe::is_dotnet_file(file.path)) return std::nullopt;
    Plan plan;
    plan.what = file.format.empty() ? "a .NET program" : file.format;
    plan.language = "Written for .NET: it comes back as C#, a project as ILSpy writes it, built with the .NET SDK.";
    plan.route = dotnet_route();
    return plan;
}

}  // namespace

extern const Part Xna;
const Part Xna{"Xna", kDocs, introduce, claim};

}  // namespace cb::parts
