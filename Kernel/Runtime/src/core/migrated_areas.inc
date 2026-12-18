// Written by Migration/Migrate.py: where each folder of the old src/ is now (Migration/Map.json). Included by
// core/testing.cpp inside cb::testing; data_path names a test's file by its path under the old src/.
inline std::filesystem::path migrated_area_path(std::string_view relative) {
    static const std::pair<std::string_view, std::string_view> kAreas[] = {
    {"analyze", "Subsystems/Analysis/src"},
    {"app", "Shells/CodeBreaker.App/src"},
    {"base", "Kernel/Core.Base/src"},
    {"build", "Subsystems/Build/src"},
    {"compare", "Subsystems/Compare/src"},
    {"core", "Kernel/Runtime/src"},
    {"coverage", "Subsystems/Verify.Coverage/src"},
    {"decompile", "Subsystems/Decompiler/src"},
    {"dotnet", "Subsystems/DotNet/src"},
    {"emulate", "Subsystems/Emulator/src"},
    {"engine", "Subsystems/Engine/src"},
    {"exact", "Subsystems/Verify.Exact/src"},
    {"formats", "Drivers/Formats/src"},
    {"invert", "Subsystems/Invert/src"},
    {"java", "Subsystems/Java/src"},
    {"jobs", "Kernel/Core.Jobs/src"},
    {"knowledge", "Kernel/Core.Knowledge/src"},
    {"l2", "Subsystems/Language.L2/src"},
    {"naming", "Subsystems/Symbols.Naming/src"},
    {"platforms", "Drivers/Formats.Platforms/src"},
    {"port", "Subsystems/Port/src"},
    {"recompile", "Subsystems/Recompile/src"},
    {"sdk", "Sdk/CodeBreaker.Sdk/src"},
    {"source", "Subsystems/Source/src"},
    {"store", "Kernel/Core.Store/src"},
    {"symbols", "Subsystems/Symbols/src"},
    {"toolchain", "Subsystems/Toolchain/src"},
    {"translate", "Subsystems/Language/src"},
    {"ui", "Shells/CodeBreaker.App/src"},
    {"verify", "Subsystems/Verify/src"},
    {"xbox360", "Subsystems/Xbox360/src"},
    {"xna", "Subsystems/Xna/src"}};
    const std::filesystem::path repository = std::filesystem::path(CB_SOURCE_DIR).parent_path();
    const std::string_view head = relative.substr(0, relative.find_first_of("/\\"));
    for (const auto& [area, folder] : kAreas)
        if (head == area) return repository / std::filesystem::path(folder) / fs::from_text(relative);
    return std::filesystem::path(CB_SOURCE_DIR) / fs::from_text(relative);
}

std::vector<std::filesystem::path> migrated_source_roots() {
    const std::filesystem::path repository = std::filesystem::path(CB_SOURCE_DIR).parent_path();
    std::vector<std::filesystem::path> out;
    for (const char* folder : {"Drivers/Formats.Platforms/src", "Drivers/Formats/src", "Kernel/Core.Base/src", "Kernel/Core.Jobs/src", "Kernel/Core.Knowledge/src", "Kernel/Core.Store/src", "Kernel/Runtime/src", "Sdk/CodeBreaker.Sdk/src", "Shells/CodeBreaker.App/src", "Subsystems/Analysis/src", "Subsystems/Build/src", "Subsystems/Compare/src", "Subsystems/Decompiler/src", "Subsystems/DotNet/src", "Subsystems/Emulator/src", "Subsystems/Engine/src", "Subsystems/Invert/src", "Subsystems/Java/src", "Subsystems/Language/src", "Subsystems/Language.L2/src", "Subsystems/Port/src", "Subsystems/Recompile/src", "Subsystems/Source/src", "Subsystems/Symbols.Naming/src", "Subsystems/Symbols/src", "Subsystems/Toolchain/src", "Subsystems/Verify.Coverage/src", "Subsystems/Verify.Exact/src", "Subsystems/Verify/src", "Subsystems/Xbox360/src", "Subsystems/Xna/src"})
        out.push_back(repository / folder);
    return out;
}
