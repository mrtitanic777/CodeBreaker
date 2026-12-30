// knowledge/header_folders.cpp -- see header_folders.hpp.
#include "knowledge/header_folders.hpp"

#include <string>
#include <system_error>

#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::knowledge {

std::filesystem::path HeaderFolders::shipped(const std::filesystem::path& checkout_root) {
    return checkout_root / "config" / "knowledge" / "windows" / "openwatcom";
}

HeaderFolders HeaderFolders::standard(const std::filesystem::path& openwatcom_root, const std::filesystem::path& reference_root,
                                      const std::filesystem::path& checkout_root) {
    const auto compiler = [&](const char* folder) {   // the installed compiler's, else the shipped one
        const std::filesystem::path installed = openwatcom_root.empty() ? std::filesystem::path() : openwatcom_root / "h" / folder;
        std::error_code ec;
        return !installed.empty() && std::filesystem::is_directory(installed, ec) ? installed : shipped(checkout_root) / folder;
    };
    const auto existing = [](std::initializer_list<std::filesystem::path> dirs) {
        std::vector<std::filesystem::path> out;
        for (const auto& d : dirs) {
            if (!d.empty() && std::filesystem::is_directory(d)) out.push_back(d);
        }
        return out;
    };
    HeaderFolders f;
    f.w32 = existing({compiler("nt"),
                      reference_root / "WIN32SDK" / "MSTOOLS" / "INCLUDE", reference_root / "Microsoft Windows 95 DDK" / "INC32",
                      reference_root / "sdk" / "MSTOOLS" / "INCLUDE", reference_root / "ddk" / "ddk" / "inc",   // (Windows NT 4's kits)
                      reference_root / "ddk" / "ddk" / "src" / "storage" / "inc", reference_root / "ddk" / "ddk" / "src" / "video" / "inc",
                      reference_root / "ddk" / "ddk" / "src" / "network" / "inc"});
    f.w16 = existing({compiler("win"), reference_root / "Microsoft Windows 95 DDK" / "INC16"});
    f.w64 = windows_sdk_include();
    return f;
}

std::vector<std::filesystem::path> windows_sdk_include() {
    std::vector<std::filesystem::path> kits;
    if (const auto dir = env::get("WindowsSdkDir"); dir && !dir->empty()) kits.push_back(fs::from_text(*dir));
    kits.emplace_back("C:/Program Files (x86)/Windows Kits/10");
    // (versions compare as numbers, part by part: 10.0.26100.0 after 10.0.9600.0)
    const auto parts = [](const std::string& v) {
        std::vector<long> out;
        for (std::string_view p : text::split(v, '.')) out.push_back(text::parse_int<long>(p).value_or(0));
        return out;
    };
    for (const std::filesystem::path& kit : kits) {
        std::error_code ec;
        std::filesystem::path newest;
        std::string newest_name;
        for (const auto& entry : std::filesystem::directory_iterator(kit / "Include", ec)) {
            const std::string name = fs::to_text(entry.path().filename());
            if (!entry.is_directory(ec) || !name.starts_with("10.") || !std::filesystem::is_regular_file(entry.path() / "um" / "windows.h", ec)) continue;
            if (newest.empty() || parts(name) > parts(newest_name)) {
                newest = entry.path();
                newest_name = name;
            }
        }
        if (!newest.empty()) return {newest / "um", newest / "shared"};
    }
    return {};
}

}  // namespace cb::knowledge
