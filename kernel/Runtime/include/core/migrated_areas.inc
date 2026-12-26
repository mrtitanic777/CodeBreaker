// Written for stage 2: where each folder of the old src/ is now. Included by core/testing.cpp
// inside cb::testing. data_path names a test's file by its path under the old src/ ("decompile/testdata/x.bin"):
// that is now <Component>/tests/... (test data), <Component>/src/... (code and its data), <Component>/include/<area>/...
// (headers) or <Component>/src/<area>/... (an engine kept whole). With two areas in one component, src/ and tests/
// hold a folder per area.
struct MigratedArea { std::string_view area, component; bool shared; };
inline const MigratedArea kMigratedAreas[] = {
    {"core", "kernel/Runtime", false},
    {"base", "kernel/Core.Base", false},
    {"cache", "kernel/Core.Cache", false},
    {"build_tools", "kernel/Core.BuildTools", false},
    {"assembler", "kernel/Core.Assembler", false},
    {"build", "kernel/Core.BuildTools", false},
    {"knowledge_base", "kernel/Core.KnowledgeBase", false},
    {"database", "kernel/Core.Database", false},
    {"knowledge", "kernel/Core.Knowledge", false},
    {"store", "kernel/Core.Store", false},
    {"jobs", "kernel/Core.Jobs", false},
    {"formats", "drivers/Formats", false},
    {"formats", "drivers/Formats.Windows", false},
    {"formats", "drivers/Formats.Archives", false},
    {"formats", "drivers/Formats.Xbox", false},
    {"formats", "drivers/Formats.Consoles", false},
    {"formats", "drivers/Formats.Media", false},
    {"platforms", "drivers/Formats.Platforms", false},
    {"toolchain", "subsystems/Toolchain", false},
    {"build", "subsystems/Build", false},
    {"symbols", "subsystems/Symbols", false},
    {"naming", "subsystems/Symbols.Naming", false},
    {"analyze", "subsystems/Analysis", false},
    {"compare", "subsystems/Compare", false},
    {"coverage", "subsystems/Verify.Coverage", false},
    {"decompile", "subsystems/Decompiler", false},
    {"decompile", "kernel/Core.Decompiler", false},
    {"decompile", "subsystems/Decompiler.Arm", false},
    {"decompile", "subsystems/Decompiler.Mips", false},
    {"decompile", "subsystems/Decompiler.PowerPC", false},
    {"decompile", "subsystems/Decompiler.Retro", false},
    {"emulate", "subsystems/Emulator", false},
    {"l2", "subsystems/Language.L2", false},
    {"translate", "subsystems/Language", false},
    {"translate", "subsystems/Language.Go", false},
    {"translate", "subsystems/Language.Rust", false},
    {"translate", "subsystems/Language.CSharp", false},
    {"translate", "subsystems/Language.Python", false},
    {"translate", "subsystems/Language.Java", false},
    {"java", "subsystems/Java", false},
    {"dotnet", "subsystems/DotNet", false},
    {"dotnet_client", "subsystems/DotNet.Client", false},
    {"xna", "subsystems/Xna", false},
    {"xbox360", "subsystems/Xbox360", false},
    {"invert", "subsystems/Invert", false},
    {"exact", "subsystems/Verify.Exact", false},
    {"port", "subsystems/Port", false},
    {"recompile", "subsystems/Recompile", false},
    {"verify", "subsystems/Verify", false},
    {"conform", "subsystems/Verify.Translate", false},
    {"source", "subsystems/Source", false},
    {"engine", "subsystems/Engine", false},
    {"sdk", "sdk/CodeBreaker.Sdk", false},
    {"app", "shells/CodeBreaker.App", true},
    {"ui", "shells/CodeBreaker.App", true},
};

// Where a test's file that is not here belongs: in the component whose copy of it is kept outside the repository
// (tools/tests/kept_outside.txt names it, or files in it when it is a folder), otherwise in the area's first component.
std::filesystem::path missing_area_path(std::string_view relative) {
    const std::filesystem::path repository = std::filesystem::path(CB_SOURCE_DIR).parent_path();
    const std::size_t cut = relative.find_first_of("/\\");
    const std::string_view head = relative.substr(0, cut);
    const std::string_view rest = cut == std::string_view::npos ? std::string_view() : relative.substr(cut + 1);
    const bool test_side = rest.find("testdata") != std::string_view::npos || rest.find("test_data") != std::string_view::npos;
    std::filesystem::path home;
    for (const MigratedArea& a : kMigratedAreas) {
        if (head != a.area) continue;
        const std::filesystem::path sub = a.shared ? std::filesystem::path(a.area) : std::filesystem::path();
        const std::filesystem::path in_repository = (std::filesystem::path(a.component) / (test_side ? "tests" : "src") / sub / fs::from_text(rest)).lexically_normal();
        const std::string name = in_repository.generic_string();
        const auto kept = kept_outside_list().lower_bound(name);
        const auto inside = kept_outside_list().lower_bound(name + "/");
        if ((kept != kept_outside_list().end() && *kept == name) || (inside != kept_outside_list().end() && inside->starts_with(name + "/")))
            return repository / in_repository;
        if (home.empty()) home = repository / in_repository;
    }
    return home.empty() ? std::filesystem::path(CB_SOURCE_DIR) / fs::from_text(relative) : home;
}

inline std::filesystem::path migrated_area_path(std::string_view relative) {
    const std::filesystem::path repository = std::filesystem::path(CB_SOURCE_DIR).parent_path();
    const std::size_t cut = relative.find_first_of("/\\");
    const std::string_view head = relative.substr(0, cut);
    const std::string_view rest = cut == std::string_view::npos ? std::string_view() : relative.substr(cut + 1);
    if (head == "..") {   // the repository's own folders ("../config/java", "../work/x"): never through the old src/
        return (repository / fs::from_text(rest)).lexically_normal();
    }
    for (const MigratedArea& a : kMigratedAreas) {
        if (head != a.area) continue;
        const std::filesystem::path comp = repository / std::filesystem::path(a.component);
        const std::filesystem::path sub = a.shared ? std::filesystem::path(a.area) : std::filesystem::path();
        const std::filesystem::path r = fs::from_text(rest);
        for (const std::filesystem::path& p : {comp / "tests" / sub / r, comp / "src" / sub / r, comp / "include" / fs::from_text(relative),
                                               comp / "src" / fs::from_text(relative), comp / "tests" / "include" / fs::from_text(relative)}) {
            std::error_code ec;
            if (std::filesystem::exists(p, ec)) return p;
        }
    }
    return missing_area_path(relative);
}

// The old src/-relative name of a file now in a component ("decompile/x86.cpp" for subsystems/Decompiler/src/x86.cpp).
std::string migrated_area_relative(const std::filesystem::path& file) {
    const std::filesystem::path repository = std::filesystem::path(CB_SOURCE_DIR).parent_path();
    std::error_code ec;
    return migrated_name(std::filesystem::relative(file, repository, ec).generic_string());
}

std::string migrated_name(const std::string& rel) {
    for (const MigratedArea& a : kMigratedAreas) {
        const std::string comp = std::string(a.component) + "/";
        if (rel.rfind(comp, 0) != 0) continue;
        std::string rest = rel.substr(comp.size());
        for (const char* side : {"include/", "src/", "tests/"}) {
            if (rest.rfind(side, 0) != 0) continue;
            rest = rest.substr(std::string(side).size());
            if (std::string(side) == "include/" || a.shared) return rest;
            if (rest.rfind(std::string(a.area) + "/", 0) == 0) return rest;
            return std::string(a.area) + "/" + rest;
        }
    }
    return rel;
}

std::vector<std::filesystem::path> migrated_source_roots() {
    const std::filesystem::path repository = std::filesystem::path(CB_SOURCE_DIR).parent_path();
    std::vector<std::filesystem::path> out;
    for (const char* folder : {"drivers/Formats", "drivers/Formats.Windows", "drivers/Formats.Archives", "drivers/Formats.Xbox", "drivers/Formats.Consoles", "drivers/Formats.Media", "drivers/Formats.Platforms", "kernel/Core.Base", "kernel/Core.Assembler", "kernel/Core.BuildTools", "kernel/Core.Cache", "kernel/Core.Decompiler", "kernel/Core.Jobs", "kernel/Core.Knowledge", "kernel/Core.KnowledgeBase", "kernel/Core.Store", "kernel/Runtime", "sdk/CodeBreaker.Sdk", "shells/CodeBreaker.App", "subsystems/Analysis", "subsystems/Build", "subsystems/Compare", "subsystems/Decompiler", "subsystems/Decompiler.Arm", "subsystems/Decompiler.Mips", "subsystems/Decompiler.PowerPC", "subsystems/Decompiler.Retro", "subsystems/DotNet", "subsystems/Emulator", "subsystems/Engine", "subsystems/Invert", "subsystems/Java", "subsystems/Language", "subsystems/Language.Go", "subsystems/Language.Rust", "subsystems/Language.CSharp", "subsystems/Language.Python", "subsystems/Language.Java", "subsystems/Language.L2", "subsystems/Port", "subsystems/Recompile", "subsystems/Source", "subsystems/Symbols", "subsystems/Symbols.Naming", "subsystems/Toolchain", "subsystems/Verify", "subsystems/Verify.Translate", "subsystems/Verify.Coverage", "subsystems/Verify.Exact", "subsystems/Xbox360", "subsystems/Xna"})
        for (const char* side : {"include", "src", "tests"})
            if (std::filesystem::is_directory(repository / folder / side)) out.push_back(repository / folder / side);
    return out;
}
