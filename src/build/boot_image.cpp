// build/boot_image.cpp -- see boot_image.hpp.
#include "build/boot_image.hpp"

#include <filesystem>
#include <format>
#include <map>
#include <string>
#include <vector>

#include "core/log.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "formats/ne.hpp"

namespace cb::build::boot_image {

namespace stdfs = std::filesystem;

namespace {

// The overlay beside the resident file: the same name ending .OVL, in any case.
stdfs::path overlay_of(const stdfs::path& resident) {
    const std::string stem = text::lower(fs::to_text(resident.stem()));
    std::error_code ec;
    for (const auto& entry : stdfs::directory_iterator(stdfs::absolute(resident).parent_path(), ec))
        if (text::lower(fs::to_text(entry.path().filename())) == stem + ".ovl") return entry.path();
    throw UsageError(std::format("boot-image: no overlay (.OVL) beside '{}'", fs::to_text(resident)));
}

}  // namespace

cli::Command command() {
    cli::Command c;
    c.name = "boot-image";
    c.summary = "a Windows 1.x boot image (WIN100.BIN + WIN100.OVL) made again, with rebuilt modules in place of the original's";
    c.area = "Build";
    c.params = {
        cli::Positional{"image", "the original WIN100.BIN (its WIN100.OVL beside it)"},
        cli::Positional{"output", "the folder to write the new image to"},
        cli::Positional{"modules", "modules to put in place of the original's of the same module name", false, true},
    };
    c.handler = [](const cli::Args& a) -> int {
        const stdfs::path resident = fs::from_text(a.required("image"));
        const stdfs::path overlay = overlay_of(resident);
        const stdfs::path folder = fs::from_text(a.required("output"));
        const Bytes res = fs::read_file(resident), ovl = fs::read_file(overlay);
        std::map<std::string, Bytes> given;
        std::map<std::string, std::string> given_from;
        for (const std::string& file : a.values("modules")) {
            Bytes data = fs::read_file(fs::from_text(file));
            const std::string name = text::upper(formats::ne::Module::open(data).module_name());
            given_from[name] = file;
            given[name] = std::move(data);
        }
        std::vector<Bytes> modules;
        for (const auto& [name, module] : formats::ne::open_boot_image(res, ovl)) {
            const std::string key = text::upper(name);
            if (const auto it = given.find(key); it != given.end()) {
                out("  {:<9} {}\n", name, given_from[key]);
                modules.push_back(std::move(it->second));
                given.erase(it);
            } else {
                out("  {:<9} the original's\n", name);
                modules.push_back(module.standalone());
            }
        }
        for (const auto& [name, data] : given) out("  {:<9} {}: the image has no such module (left out)\n", name, given_from[name]);
        const formats::ne::BootImage image = formats::ne::fuse_boot_image(res, ovl, modules);
        fs::make_dirs(folder);
        fs::write_file(folder / resident.filename(), image.resident);
        fs::write_file(folder / overlay.filename(), image.overlay);
        out("{} ({} bytes) and {} ({} bytes) written to {}\n", fs::to_text(resident.filename()), image.resident.size(), fs::to_text(overlay.filename()),
            image.overlay.size(), fs::to_text(folder));
        return kExitOk;
    };
    return c;
}

}  // namespace cb::build::boot_image
