// part.cpp -- what Build brings to CodeBreaker: its commands (base/part.hpp).
// cb-unity: alone (a program without parts must not link in what this one needs)
#include <algorithm>

#include "base/part.hpp"
#include "build/bios_image.hpp"
#include "build/boot_image.hpp"
#include "build/disc_image.hpp"
#include "build/own_tools.hpp"
#include "build/period16.hpp"
#include "build/resources.hpp"
#include "build/source_score.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "formats/detect.hpp"
#include "platforms/converted.hpp"
#include "symbols/driver_services.hpp"
#include "symbols/flat_thunk.hpp"
#include "symbols/prototypes.hpp"
#include "toolchain/vxd/driver.hpp"

namespace cb::parts {

namespace {

constexpr CommandDoc kDocs[] = {
    {"build16", "build16 <source folder>", "a 16-bit DLL built with Microsoft C 6 and LINK 5.60, compared by segment"},
    {"flat-thunk", "flat-thunk <module> [--recover DIR] [--build DIR] [--own-build DIR]", "a 32-to-16-bit thunk DLL (lz32 and its kind): its source recovered, built with the thunk compiler, ML, CL and LINK, and compared"},
    {"bios-image", "bios-image FOLDER [OUT.rom] [--original BIOS.rom]", "a BIOS's chip image made again from the folder extract wrote, with changed parts (a Dell BIOS, or UEFI firmware with --original)"},
    {"boot-image", "boot-image WIN100.BIN OUTDIR [MODULE ...]", "a Windows 1.x boot image (WIN100.BIN + WIN100.OVL) made again, with rebuilt modules in place of the original's"},
    {"driver-build", "driver-build <folder or .asm>", "assemble and link a driver, check it against the original"},
    {"resources", "resources <module> [--out DIR]", "a module's resources as .rc and files, compiled and compared"},
    {"source-score", "source-score <curated folder> <source form> [--pairs]", "a source form scored against hand-curated C of the module, by kind of gap"},
    {"disc", "disc <folder> <out.iso>", "write a CD image (also --list, --extract)"},
};

// flat-thunk: the period tools from the settings, the SDK prototypes read from the headers when first asked
cli::Command flat_thunk(const Surroundings& around) {
    build::flat_thunk::Services services;
    std::filesystem::path reference;
    try {
        reference = around.corpus->reference();
    } catch (const Error&) {   // no reference folder: flat-thunk says so when it needs one
    }
    if (!reference.empty()) services.locations.reference_roots.push_back(reference);
    services.locations.period_compiler = around.config.path("period_compiler").value_or(std::filesystem::path{});
    if (build::own_tools::available())
        services.locations.own_tools = [](build::flat_thunk::OwnTool tool, const std::vector<std::string>& arguments, const std::filesystem::path& folder) {
            const auto which = tool == build::flat_thunk::OwnTool::Compiler ? build::own_tools::Tool::Compiler : build::own_tools::Tool::Linker;
            const build::ToolOutcome made = build::own_tools::run(which, build::Processor::i386, arguments, folder, {});
            return build::flat_thunk::ToolAnswer{made.exit_code, made.out + made.err};
        };
    services.retail = around.retail();
    services.sdk = [reference, checkout = around.config.checkout_root()] {
        const auto folders = symbols::prototypes::HeaderFolders::standard(reference, checkout);
        return build::flat_thunk::sdk_prototypes(symbols::prototypes::PrototypeTable(symbols::prototypes::read_headers(folders)));
    };
    return build::flat_thunk::command(std::move(services));
}

// driver-build: CodeBreaker's assembler and linker against the Windows 95 DDK's 32-bit includes; originals from the corpus
cli::Command driver_build(const Surroundings& around) {
    build::driver::Environment environment;
    std::filesystem::path design_reference;
    try {
        design_reference = around.corpus->design_dir() / "reference";
    } catch (const Error&) {
    }
    const std::filesystem::path kit = symbols::driver_services::find_include_dir(around.config.text("driver_kit"), design_reference);
    environment.tools = build::driver::find_tools(kit, around.config.state());
    environment.retail = around.retail();
    for (const auto& [name, copies] : *around.corpus->index())
        if (!copies.empty() && formats::detect::holds_drivers(copies.front())) environment.corpus_drivers.push_back(copies.front());
    std::sort(environment.corpus_drivers.begin(), environment.corpus_drivers.end(), [](const auto& a, const auto& b) {
        std::error_code ea, eb;
        const auto sa = std::filesystem::file_size(a, ea), sb = std::filesystem::file_size(b, eb);
        return sa != sb ? sa < sb : fs::to_text(a) < fs::to_text(b);
    });
    environment.state = around.config.state();
    return build::driver::command(environment);
}

void introduce(Commands& commands, const Surroundings& around) {
    commands.later("flat-thunk", [around] { return flat_thunk(around); });
    commands.later("driver-build", [around] { return driver_build(around); });
    // a module's resources as .rc and files, compiled and compared; without --out into the module's project folder
    // (Converted/<name>/assets/resources/)
    commands.later("resources", [around] {
        build::resources::Environment environment;
        environment.retail = around.retail();
        environment.project = [converted = around.config.converted_root()](const std::filesystem::path& binary) { return store::converted::Store(converted).project(binary); };
        return build::resources::command(environment);
    });
    commands.set(build::source_score::command());
    commands.set(build::disc_image::command());
    commands.set(build::bios_image::command());   // (a Dell BIOS's chip image made again)
    commands.set(build::boot_image::command());   // (a Windows 1.x WIN100.BIN + WIN100.OVL made again)
    // a Win16 module built with the period toolchain (Microsoft C 6 on the DOS executive), compared with the original
    commands.set(build::period16::command(build::period16::Environment{around.config, around.corpus}));
}

}  // namespace

extern const Part Build;
const Part Build{"Build", kDocs, introduce};

}  // namespace cb::parts
