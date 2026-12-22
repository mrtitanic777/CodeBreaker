// Written for stage 2: where each folder of the old src/ is now. Included by core/testing.cpp
// inside cb::testing. data_path names a test's file by its path under the old src/ ("decompile/testdata/x.bin"):
// that is now <Component>/tests/... (test data), <Component>/src/... (code and its data), <Component>/include/<area>/...
// (headers) or <Component>/src/<area>/... (an engine kept whole). With two areas in one component, src/ and tests/
// hold a folder per area.
struct MigratedArea { std::string_view area, component; bool shared; };
inline const MigratedArea kMigratedAreas[] = {
    {"core", "Kernel/Runtime", false},
    {"base", "Kernel/Core.Base", false},
    {"knowledge", "Kernel/Core.Knowledge", false},
    {"store", "Kernel/Core.Store", false},
    {"jobs", "Kernel/Core.Jobs", false},
    {"formats", "Drivers/Formats", false},
    {"formats", "Drivers/Formats.Windows", false},
    {"formats", "Drivers/Formats.Archives", false},
    {"formats", "Drivers/Formats.Xbox", false},
    {"formats", "Drivers/Formats.Consoles", false},
    {"formats", "Drivers/Formats.Media", false},
    {"platforms", "Drivers/Formats.Platforms", false},
    {"toolchain", "Subsystems/Toolchain", false},
    {"build", "Subsystems/Build", false},
    {"symbols", "Subsystems/Symbols", false},
    {"naming", "Subsystems/Symbols.Naming", false},
    {"analyze", "Subsystems/Analysis", false},
    {"compare", "Subsystems/Compare", false},
    {"coverage", "Subsystems/Verify.Coverage", false},
    {"decompile", "Subsystems/Decompiler", false},
    {"decompile", "Subsystems/Decompiler.Arm", false},
    {"decompile", "Subsystems/Decompiler.Mips", false},
    {"decompile", "Subsystems/Decompiler.PowerPC", false},
    {"decompile", "Subsystems/Decompiler.Retro", false},
    {"emulate", "Subsystems/Emulator", false},
    {"l2", "Subsystems/Language.L2", false},
    {"translate", "Subsystems/Language", false},
    {"translate", "Subsystems/Language.Go", false},
    {"translate", "Subsystems/Language.Rust", false},
    {"translate", "Subsystems/Language.CSharp", false},
    {"translate", "Subsystems/Language.Python", false},
    {"translate", "Subsystems/Language.Java", false},
    {"java", "Subsystems/Java", false},
    {"dotnet", "Subsystems/DotNet", false},
    {"xna", "Subsystems/Xna", false},
    {"xbox360", "Subsystems/Xbox360", false},
    {"invert", "Subsystems/Invert", false},
    {"exact", "Subsystems/Verify.Exact", false},
    {"port", "Subsystems/Port", false},
    {"recompile", "Subsystems/Recompile", false},
    {"verify", "Subsystems/Verify", false},
    {"source", "Subsystems/Source", false},
    {"engine", "Subsystems/Engine", false},
    {"sdk", "Sdk/CodeBreaker.Sdk", false},
    {"app", "Shells/CodeBreaker.App", true},
    {"ui", "Shells/CodeBreaker.App", true},
};

inline std::filesystem::path migrated_area_path(std::string_view relative) {
    const std::filesystem::path repository = std::filesystem::path(CB_SOURCE_DIR).parent_path();
    const std::size_t cut = relative.find_first_of("/\\");
    const std::string_view head = relative.substr(0, cut);
    const std::string_view rest = cut == std::string_view::npos ? std::string_view() : relative.substr(cut + 1);
    if (head == "..") {   // the repository's own folders ("../config/java", "../work/x"): never through the old src/
        return (repository / fs::from_text(rest)).lexically_normal();
    }
    const MigratedArea* first = nullptr;   // (an area may span components: formats and its driver folders; the first is its home)
    for (const MigratedArea& a : kMigratedAreas) {
        if (head != a.area) continue;
        if (!first) first = &a;
        const std::filesystem::path comp = repository / std::filesystem::path(a.component);
        const std::filesystem::path sub = a.shared ? std::filesystem::path(a.area) : std::filesystem::path();
        const std::filesystem::path r = fs::from_text(rest);
        for (const std::filesystem::path& p : {comp / "tests" / sub / r, comp / "src" / sub / r, comp / "include" / fs::from_text(relative),
                                               comp / "src" / fs::from_text(relative), comp / "tests" / "include" / fs::from_text(relative)}) {
            std::error_code ec;
            if (std::filesystem::exists(p, ec)) return p;
        }
    }
    if (first) {
        const std::filesystem::path comp = repository / std::filesystem::path(first->component);
        const std::filesystem::path sub = first->shared ? std::filesystem::path(first->area) : std::filesystem::path();
        const bool test_side = rest.find("testdata") != std::string_view::npos || rest.find("test_data") != std::string_view::npos;
        return comp / (test_side ? "tests" : "src") / sub / fs::from_text(rest);
    }
    return std::filesystem::path(CB_SOURCE_DIR) / fs::from_text(relative);
}

// The old src/-relative name of a file now in a component ("decompile/x86.cpp" for Subsystems/Decompiler/src/x86.cpp).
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
    for (const char* folder : {"Drivers/Formats", "Drivers/Formats.Windows", "Drivers/Formats.Archives", "Drivers/Formats.Xbox", "Drivers/Formats.Consoles", "Drivers/Formats.Media", "Drivers/Formats.Platforms", "Kernel/Core.Base", "Kernel/Core.Jobs", "Kernel/Core.Knowledge", "Kernel/Core.Store", "Kernel/Runtime", "Sdk/CodeBreaker.Sdk", "Shells/CodeBreaker.App", "Subsystems/Analysis", "Subsystems/Build", "Subsystems/Compare", "Subsystems/Decompiler", "Subsystems/Decompiler.Arm", "Subsystems/Decompiler.Mips", "Subsystems/Decompiler.PowerPC", "Subsystems/Decompiler.Retro", "Subsystems/DotNet", "Subsystems/Emulator", "Subsystems/Engine", "Subsystems/Invert", "Subsystems/Java", "Subsystems/Language", "Subsystems/Language.Go", "Subsystems/Language.Rust", "Subsystems/Language.CSharp", "Subsystems/Language.Python", "Subsystems/Language.Java", "Subsystems/Language.L2", "Subsystems/Port", "Subsystems/Recompile", "Subsystems/Source", "Subsystems/Symbols", "Subsystems/Symbols.Naming", "Subsystems/Toolchain", "Subsystems/Verify", "Subsystems/Verify.Coverage", "Subsystems/Verify.Exact", "Subsystems/Xbox360", "Subsystems/Xna"})
        for (const char* side : {"include", "src", "tests"})
            if (std::filesystem::is_directory(repository / folder / side)) out.push_back(repository / folder / side);
    return out;
}
