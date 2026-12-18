#include "java/projects/package.hpp"

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "java/parse.hpp"

namespace {

namespace pr = cb::java::projects;
namespace ir = cb::java::ir;

// A project folder of the tests: one manifest for an invented program ("demo"), written to a temporary folder.
struct DemoProjects {
    cb::fs::ScopedTempDir dir{"cbprojects-demo"};
    DemoProjects() {
        cb::fs::write_text(dir.path() / "demo" / "manifest.json", R"({
  "name": "demo",
  "description": "Demo, prototype to release: edition profiles and reports.",
  "packages": ["org.demo", "com.demoware"],
  "classes": ["Demo", "DemoApplet", "DemoServer", "Prototype"],
  "options": ["edition", "demo_version"],
  "profile_prefixes": ["demo_"]
})");
    }
    std::filesystem::path path() const { return dir.path(); }
};

std::vector<ir::JClass> classes_of(std::initializer_list<const char*> sources) {
    std::vector<ir::JClass> out;
    for (const char* s : sources) out.push_back(cb::java::parse::parse_source(s));
    return out;
}

CB_TEST("java.projects.reads_a_manifest", [] {
    const DemoProjects demo;
    const pr::ProjectSet set(demo.path());
    CB_CHECK_EQ(set.manifests().size(), std::size_t{1});
    const pr::Manifest& m = set.manifests()[0];
    CB_CHECK_EQ(m.name, "demo");
    CB_CHECK((m.packages == std::vector<std::string>{"org.demo", "com.demoware"}));
    CB_CHECK((m.classes == std::vector<std::string>{"Demo", "DemoApplet", "DemoServer", "Prototype"}));
    CB_CHECK((m.options == std::vector<std::string>{"edition", "demo_version"}));
    CB_CHECK((m.profile_prefixes == std::vector<std::string>{"demo_"}));
    CB_CHECK(m.description.starts_with("Demo, prototype to release"));
});

CB_TEST("java.projects.manifests_come_in_folder_order_and_default_their_name", [] {
    cb::fs::ScopedTempDir tmp("cbprojects");
    cb::fs::write_text(tmp.path() / "zeta" / "manifest.json", R"({"packages": ["z."]})");
    cb::fs::write_text(tmp.path() / "alpha" / "manifest.json", R"({"name": "Alpha Game", "classes": ["Main", 7], "options": "edition"})");
    cb::fs::write_text(tmp.path() / "empty" / "readme.txt", "no manifest here");
    cb::fs::write_text(tmp.path() / "loose.json", "{}");
    const pr::ProjectSet set(tmp.path());
    CB_CHECK_EQ(set.manifests().size(), std::size_t{2});
    CB_CHECK_EQ(set.manifests()[0].name, "Alpha Game");   // folder alpha: the manifest's own name wins
    CB_CHECK((set.manifests()[0].classes == std::vector<std::string>{"Main"}));   // a non-string entry is no class name
    CB_CHECK(set.manifests()[0].options.empty());                                 // "options" that is not a list is nothing
    CB_CHECK_EQ(set.manifests()[1].name, "zeta");   // no "name": the folder's
    CB_CHECK(pr::ProjectSet(tmp.path() / "absent").manifests().empty());
});

CB_TEST("java.projects.a_broken_manifest_is_a_format_error", [] {
    cb::fs::ScopedTempDir tmp("cbprojects");
    cb::fs::write_text(tmp.path() / "bad" / "manifest.json", "{ not json");
    CB_CHECK_THROWS_AS(cb::FormatError, (void)pr::ProjectSet(tmp.path()));
    cb::fs::write_text(tmp.path() / "bad" / "manifest.json", "[1, 2]");
    CB_CHECK_THROWS_AS(cb::FormatError, (void)pr::ProjectSet(tmp.path()));
});

CB_TEST("java.projects.matches", [] {
    const DemoProjects demo;
    const pr::ProjectSet set(demo.path());
    const pr::Manifest& m = set.manifests()[0];
    CB_CHECK(pr::matches(m, classes_of({"package org.demo.src;\npublic class Block { }"})));
    CB_CHECK(pr::matches(m, classes_of({"package a;\npublic class A { }", "package com.demoware.nbt;\npublic class B { }"})));
    CB_CHECK(pr::matches(m, classes_of({"public class Prototype { }"})));   // by name, in no package
    CB_CHECK(!pr::matches(m, classes_of({"package org.apache;\npublic class Block { }"})));
    CB_CHECK(!pr::matches(m, {}));
});

CB_TEST("java.projects.choose", [] {
    const DemoProjects demo;
    const pr::ProjectSet set(demo.path());
    const auto demo_classes = classes_of({"package org.demo.src;\npublic class Block { }"});
    const auto other = classes_of({"package org.apache;\npublic class Thing { }"});
    CB_CHECK_EQ(set.choose(other), "generic");
    CB_CHECK_EQ(set.choose(demo_classes), "demo");                                    // by the program's marks
    CB_CHECK_EQ(set.choose(other, "", {{"edition", "alpha"}}), "demo");       // by a claimed option
    CB_CHECK_EQ(set.choose(other, "", {{"demo_version", "1.2"}}), "demo");
    CB_CHECK_EQ(set.choose(demo_classes, "generic"), "generic");                           // asked for beats everything
    CB_CHECK_EQ(set.choose(other, "demo"), "demo");
    CB_CHECK_THROWS_AS(cb::UsageError, (void)set.choose(other, "tetris"));
    CB_CHECK(pr::given({{"edition", "x"}, {"other", ""}}) == std::set<std::string, std::less<>>{"edition"});
    CB_CHECK(pr::given({}).empty());
});

CB_TEST("java.projects.for_profile", [] {
    const DemoProjects demo;
    const pr::ProjectSet set(demo.path());
    CB_CHECK_EQ(set.for_profile("demo_alpha").value_or("-"), "demo");
    CB_CHECK(!set.for_profile("xbox360_default"));
    CB_CHECK(!set.for_profile("demo"));   // the prefix is `demo_`
});

CB_TEST("java.projects.project_lookup", [] {
    const DemoProjects demo;
    pr::ProjectSet set(demo.path());
    CB_CHECK_EQ(set.project("generic").name, "generic");
    CB_CHECK(&set.project("") == &set.project("generic"));
    CB_CHECK_THROWS_AS(cb::UsageError, (void)set.project("tetris"));
    CB_CHECK_THROWS_AS(cb::UnsupportedError, (void)set.project("demo"));   // a manifest, but no code in this set
    auto added = std::make_unique<pr::Project>();
    const pr::Project* raw = added.get();
    set.add("demo", std::move(added));
    CB_CHECK(&set.project("demo") == raw);
    CB_CHECK_EQ(set.project("demo").name, "demo");
});

CB_TEST("java.projects.the_generic_project_does_nothing", [] {
    pr::Project generic;
    CB_CHECK(!generic.profile_for({}, {}));
    CB_CHECK(!generic.profile_for({{"edition", ""}}, {}));   // an option with no value is not given
    CB_CHECK_THROWS_AS(cb::UsageError, (void)generic.profile_for({{"edition", "alpha"}}, {}));
    CB_CHECK_THROWS_AS(cb::UsageError, (void)generic.profile_for({{"version", "1.0"}}, {}));
    CB_CHECK_EQ(generic.finalize_text("int x;", "xbox360"), "int x;");
    cb::Arena arena;
    const pr::Patched patched = generic.ir_patches(arena, {}, std::nullopt);
    CB_CHECK(!patched.detail.has_value());
    int said = 0;
    generic.after_emit("out", std::nullopt, patched, [&](std::string_view) { ++said; });
    generic.after_construction("out", std::nullopt, [&](std::string_view) { ++said; });
    generic.reports("java", "out", {}, [&](std::string_view) { ++said; });
    CB_CHECK_EQ(said, 0);
    CB_CHECK_EQ(generic.registrars[0], R"(register\w*)");
});

}  // namespace
