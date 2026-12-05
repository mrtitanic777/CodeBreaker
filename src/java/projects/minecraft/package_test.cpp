// Tests of the Minecraft project: the profiles it registers, the edition it picks, and the hooks on both targets.

#include <memory>
#include <string>
#include <vector>

#include "core/arena.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "java/parse.hpp"
#include "java/projects/minecraft/package.hpp"

namespace {

namespace mc = cb::java::projects::minecraft;
namespace pr = cb::java::projects;
namespace ir = cb::java::ir;

struct Lines {
    std::vector<std::string> lines;
    pr::Progress sink() {
        return [this](std::string_view s) { lines.emplace_back(s); };
    }
    bool has(std::string_view needle) const {
        for (const std::string& l : lines)
            if (l.find(needle) != std::string::npos) return true;
        return false;
    }
};

std::vector<ir::JClass> parsed(std::initializer_list<const char*> sources) {
    std::vector<ir::JClass> out;
    for (const char* s : sources) out.push_back(cb::java::parse::parse_source(s));
    return out;
}

// The manifest of the Minecraft project, as the project set reads it from the lane's projects folder.
std::filesystem::path real_projects() { return cb::testing::data_path("../config/java/projects"); }

std::vector<ir::JClass> manifest_classes(std::initializer_list<const char*> sources) { return parsed(sources); }

CB_TEST("java.minecraft.package.reads_the_real_manifest", [] {
    const pr::ProjectSet set(real_projects());
    CB_CHECK_EQ(set.manifests().size(), std::size_t{1});
    const pr::Manifest& m = set.manifests()[0];
    CB_CHECK_EQ(m.name, "minecraft");
    CB_CHECK((m.packages == std::vector<std::string>{"net.minecraft", "com.mojang"}));
    CB_CHECK((m.classes == std::vector<std::string>{"Minecraft", "MinecraftApplet", "MinecraftServer", "RubyDung"}));
    CB_CHECK((m.options == std::vector<std::string>{"edition", "mc_version"}));
    CB_CHECK((m.profile_prefixes == std::vector<std::string>{"minecraft_"}));
    CB_CHECK(m.description.starts_with("Minecraft, RubyDung to release"));
});

CB_TEST("java.minecraft.package.the_manifest_claims_the_program", [] {
    const pr::ProjectSet set(real_projects());
    const pr::Manifest& m = set.manifests()[0];
    CB_CHECK(pr::matches(m, manifest_classes({"package net.minecraft.src;\npublic class Block { }"})));
    CB_CHECK(pr::matches(m, manifest_classes({"package a;\npublic class A { }", "package com.mojang.nbt;\npublic class B { }"})));
    CB_CHECK(pr::matches(m, manifest_classes({"public class RubyDung { }"})));   // by name, in no package
    CB_CHECK(!pr::matches(m, manifest_classes({"package org.apache;\npublic class Block { }"})));
    const auto mc = manifest_classes({"package net.minecraft.src;\npublic class Block { }"});
    const auto other = manifest_classes({"package org.apache;\npublic class Thing { }"});
    CB_CHECK_EQ(set.choose(other), "generic");
    CB_CHECK_EQ(set.choose(mc), "minecraft");                                      // by the program's marks
    CB_CHECK_EQ(set.choose(other, "", {{"edition", "alpha"}}), "minecraft");       // by a claimed option
    CB_CHECK_EQ(set.choose(other, "", {{"mc_version", "1.2"}}), "minecraft");
    CB_CHECK_EQ(set.for_profile("minecraft_alpha").value_or("-"), "minecraft");
    CB_CHECK(!set.for_profile("minecraft"));   // the prefix is `minecraft_`
});

CB_TEST("java.minecraft.package.the_project_has_a_platform_layer_of_its_own", [] {
    const mc::Minecraft m({}, "layer");
    CB_CHECK(m.platform_folder() == std::filesystem::path("layer"));
    CB_CHECK(cb::java::projects::Project().platform_folder().empty());   // the generic project has none
});

CB_TEST("java.minecraft.package.registers_the_seven_era_profiles", [] {
    cb::java::profiles::ProfileSet set;
    mc::register_profiles(set);
    const std::vector<std::string> expected = {"generic",           "minecraft_alpha",    "minecraft_beta",    "minecraft_indev",
                                               "minecraft_infdev",  "minecraft_release",  "minecraft_rubydung", "minecraft_xbox360"};
    CB_CHECK(set.names() == expected);
    for (const std::string& name : set.names()) {
        const auto& p = set.get(name);
        if (name == "generic") {
            CB_CHECK(p.heavy_types_high.empty());
        } else {
            // the Tessellator's by-value copy is HIGH on every era
            CB_CHECK((p.heavy_types_high == std::vector<std::string>{"Tesselator", "Tessellator"}));
            CB_CHECK_EQ(p.name, name);
        }
    }
    CB_CHECK(!set.get("minecraft_xbox360").static_init_order.empty());
});

CB_TEST("java.minecraft.package.the_project_carries_its_data", [] {
    const mc::Minecraft m;
    CB_CHECK_EQ(m.name, "minecraft");
    CB_CHECK_EQ(m.char_map.at(0x2302), std::uint32_t{127});
    CB_CHECK_EQ(m.registrars.size(), std::size_t{4});
    CB_CHECK_EQ(m.registrars[2], R"(register\w*)");
});

CB_TEST("java.minecraft.package.profile_for_follows_edition_then_version_then_source", [] {
    const mc::Minecraft m;
    const std::vector<ir::JClass> none;
    CB_CHECK_EQ(m.profile_for({{"edition", "alpha"}}, none).value(), "minecraft_alpha");
    CB_CHECK_EQ(m.profile_for({{"mc_version", "b1.6.6"}}, none).value(), "minecraft_beta");
    CB_CHECK_EQ(m.profile_for({}, parsed({"package com.mojang.rubydung;\npublic class RubyDung { }"})).value(), "minecraft_rubydung");
    // nothing decides: the default profile
    CB_CHECK_EQ(m.profile_for({}, none).value(), std::string(mc::kDefaultProfile));
    CB_CHECK_THROWS_AS(cb::UsageError, (void)m.profile_for({{"edition", "pocket"}}, none));
});

CB_TEST("java.minecraft.package.the_console_fixes_run_only_on_the_console", [] {
    mc::Minecraft m;
    cb::Arena arena;
    const std::vector<cb::translate::ir::Node*> units;
    const mc::Fixes other = mc::fixes_of(m.ir_patches(arena, units, "pc"));
    CB_CHECK(!other.sound && other.applet && !other.render);   // (the applet ping is gone on every platform: no applet anywhere)
    const mc::Fixes none = mc::fixes_of(m.ir_patches(arena, units, std::nullopt));
    CB_CHECK(!none.sound && none.applet && !none.render);
    const mc::Fixes console = mc::fixes_of(m.ir_patches(arena, units, "xbox360"));
    CB_CHECK(console.sound && console.applet && console.render);
    CB_CHECK_EQ(console.sound->sites, std::size_t{0});

    const std::string gl = "void f() { int n = GL11::glRenderMode(GL11::GL_SELECT); }\n";
    CB_CHECK_EQ(m.finalize_text(gl, "pc"), gl);
    CB_CHECK_EQ(m.finalize_text(gl, std::nullopt), gl);
});

CB_TEST("java.minecraft.package.after_construction_tags_key_presses", [] {
    cb::fs::ScopedTempDir tmp("cbmcpkg");
    cb::fs::write_text(tmp.path() / "Minecraft.cpp",
                       "void Minecraft::runTick() {\n\tif (Keyboard::getEventKey() == Keyboard::KEY_F1) { toggleHud(); }\n}\n");
    mc::Minecraft m;
    Lines out;
    m.after_construction(tmp.path(), "pc", out.sink());
    CB_CHECK(out.lines.empty());   // not the console: untouched
    m.after_construction(tmp.path(), "xbox360", out.sink());
    CB_CHECK(out.has("[keybind] tagged 1 keyboard key-press site(s)"));
    CB_CHECK(cb::fs::read_text(tmp.path() / "Minecraft.cpp").find("CBJ-KEYBIND[KEY_F1=") != std::string::npos);
    CB_CHECK(std::filesystem::exists(tmp.path() / "KEYBIND_INDEX.md"));
});

CB_TEST("java.minecraft.package.after_emit_on_a_clean_tree_says_nothing_but_the_menu_anchors", [] {
    cb::fs::ScopedTempDir tmp("cbmcpkg");
    mc::Minecraft m;
    Lines out;
    m.after_emit(tmp.path(), "pc", {}, out.sink());
    CB_CHECK(out.lines.empty());
    // the console, with nothing patched and a tree that has none of the files: only the controller anchors are missing
    m.after_emit(tmp.path(), "xbox360", {}, out.sink());
    CB_CHECK(out.has("[controller] WARNING: menu-nav anchor(s) not found"));
    CB_CHECK(!out.has("[sound]") && !out.has("[applet]") && !out.has("[render]"));
});

CB_TEST("java.minecraft.package.after_emit_reports_the_fixes_that_ran", [] {
    cb::fs::ScopedTempDir tmp("cbmcpkg");
    mc::Minecraft m;
    mc::Fixes fixes;
    fixes.sound = cb::java::projects::minecraft::sound_fix::Report{};
    fixes.sound->sites = 3;
    fixes.sound->files = {{"SoundManager.cpp", 2, 1}};
    fixes.render = cb::java::projects::minecraft::render_fix::Report{};
    fixes.render->update = 1;
    fixes.render->hurt = 2;
    pr::Patched patched;
    patched.detail = fixes;
    Lines out;
    m.after_emit(tmp.path(), "xbox360", patched, out.sink());
    CB_CHECK(out.has("[sound] SFX+music bypass: 3 site(s) routed to the XACT bridge across 1 file(s)"));
    CB_CHECK(out.has("[render] chunk-rebuild budget applied to updateRenderers (1 site(s))"));
    CB_CHECK(out.has("[render] hurt-camera 0/0 NaN guard applied (2 site(s))"));
    CB_CHECK(!out.has("[applet]"));
});

CB_TEST("java.minecraft.package.reports_write_the_manifest_and_the_coverage", [] {
    cb::fs::ScopedTempDir tmp("cbmcpkg");
    const auto java_dir = cb::testing::data_path("java/projects/minecraft/testdata/content_java");
    mc::Minecraft m;
    Lines out;
    const std::vector<std::string> runtime = {"Thread.cpp"};
    m.reports(java_dir, tmp.path(), runtime, out.sink());
    CB_CHECK(out.has("[content] asset manifest written to"));
    CB_CHECK(out.has("[platform] coverage report written to"));
    CB_CHECK(!out.has("[achievements]"));   // the tree defines none
    CB_CHECK(std::filesystem::exists(tmp.path() / "Content.md"));
    CB_CHECK(std::filesystem::exists(tmp.path() / "PLATFORM_COVERAGE.md"));
});

}  // namespace
