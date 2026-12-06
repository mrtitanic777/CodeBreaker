// Tests of the Minecraft project's own platform layer (config/java/projects/minecraft/platform): its references, companions and wording, laid over
// the generic platform layer for a conversion of this project and for no other.
#include <set>
#include <string>

#include "core/fs.hpp"
#include "core/testing.hpp"
#include "java/console/platform_refs.hpp"
#include "java/projects/minecraft/package.hpp"
#include "java/projects/wording.hpp"

namespace {

using namespace cb;
namespace pr = cb::java::console::platform_refs;
namespace stdfs = std::filesystem;

stdfs::path generic_reference() { return testing::data_path("../config/java/platform/reference"); }
stdfs::path pc_reference() { return testing::data_path("../config/java/platform/pc/reference"); }
stdfs::path layer() { return testing::data_path("../config/java/projects/minecraft/platform"); }

bool has(const std::string& text, std::string_view needle) { return text.find(needle) != std::string::npos; }

pr::EmitOptions chosen() {
    pr::EmitOptions options;
    options.projects = {layer()};
    options.wording = java::projects::Wording::read(layer() / "wording.txt");
    return options;
}

CB_TEST("java.minecraft.platform_layer.the_project_has_one_and_says_so", [] {
    const java::projects::minecraft::Minecraft m(generic_reference(), layer());
    CB_CHECK(m.platform_folder() == layer());
    CB_CHECK(stdfs::is_directory(layer() / "reference") && stdfs::is_directory(layer() / "companions"));
    CB_CHECK(!java::projects::Wording::read(layer() / "wording.txt").empty());
});

CB_TEST("java.minecraft.platform_layer.its_references_and_companions_come_with_the_project", [] {
    fs::ScopedTempDir out("cb-mc-layer");
    pr::EmitOptions options = chosen();
    options.main_class = "Minecraft";
    const pr::Emitted e = pr::emit_references(out.path(), generic_reference(), options);
    CB_CHECK(e.bases.contains("Audio") && e.bases.contains("Textures.ext") && e.bases.contains("Main"));
    CB_CHECK(e.bases.contains("Tesselator") && e.bases.contains("Textures") && e.bases.contains("XactAudio"));   // companions
    std::set<std::string> references;
    for (const std::string& b : e.bases) {
        if (pr::available_references(generic_reference()).contains(b) || pr::available_references(layer() / "reference").contains(b)) references.insert(b);
    }
    CB_CHECK_EQ(references.size(), std::size_t{24});   // the generic 23 and the project's Audio
    CB_CHECK(pr::verify_integrated(out.path(), references).empty());
    CB_CHECK(has(fs::read_text(out.path() / "SoundSystem.h"), "#include \"Audio.h\""));
    CB_CHECK(has(fs::read_text(out.path() / "Main.cpp"), "Minecraft::main(args);"));
    const pr::Audit audit = pr::audit_references(generic_reference(), options.projects);
    CB_CHECK(audit.orphans.empty() && audit.complete.contains("Audio"));
});

CB_TEST("java.minecraft.platform_layer.its_entry_file_is_the_one_a_program_with_no_main_gets", [] {
    fs::ScopedTempDir out("cb-mc-layer");
    pr::EmitOptions options = chosen();   // no main class, no Runnable shell
    pr::emit_references(out.path(), generic_reference(), options);
    CB_CHECK(has(fs::read_text(out.path() / "Main.cpp"), "MinecraftImpl"));
    fs::ScopedTempDir plain("cb-mc-layer");
    pr::emit_references(plain.path(), generic_reference(), {});   // no project: no entry file at all
    CB_CHECK(!stdfs::exists(plain.path() / "Main.cpp"));
});

CB_TEST("java.minecraft.platform_layer.the_generic_layer_names_no_program_and_the_wording_names_this_one", [] {
    for (const bool pc : {false, true}) {
        const stdfs::path reference = pc ? pc_reference() : generic_reference();
        fs::ScopedTempDir generic("cb-mc-layer"), named("cb-mc-layer");
        pr::EmitOptions plain;
        plain.main_class = "Game";
        plain.platform = pc ? pr::Platform::PcOpenGl : pr::Platform::Xbox360;
        pr::EmitOptions mine = chosen();
        mine.main_class = "Game";
        mine.platform = plain.platform;
        pr::emit_references(generic.path(), reference, plain);
        pr::emit_references(named.path(), reference, mine);
        for (const char* file : {"Display.h", "Display.cpp"}) {
            if (!stdfs::exists(generic.path() / file)) continue;
            CB_CHECK(!has(fs::read_text(generic.path() / file), "Minecraft"));
            CB_CHECK(has(fs::read_text(named.path() / file), "Minecraft") || !has(fs::read_text(generic.path() / file), "Game"));
        }
    }
    // the title of the window, word for word
    fs::ScopedTempDir named("cb-mc-layer");
    pr::EmitOptions mine = chosen();
    mine.platform = pr::Platform::PcOpenGl;
    pr::emit_references(named.path(), pc_reference(), mine);
    CB_CHECK(has(fs::read_text(named.path() / "Display.cpp"), "std::string g_title = \"Minecraft\";"));
    fs::ScopedTempDir plain("cb-mc-layer");
    pr::EmitOptions generic;
    generic.platform = pr::Platform::PcOpenGl;
    pr::emit_references(plain.path(), pc_reference(), generic);
    CB_CHECK(has(fs::read_text(plain.path() / "Display.cpp"), "std::string g_title = \"Game\";"));
});

}  // namespace
