// Tests of build/bios_image.hpp: the folder `extract` writes from a BIOS update, and the chip's image made of it again.
#include "build/bios_image.hpp"

#include <filesystem>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "formats/dell_bios.hpp"
#include "formats/dell_test_image.hpp"
#include "formats/png.hpp"
#include "formats/uefi.hpp"
#include "formats/uefi_test_image.hpp"

namespace {

using namespace cb;
using namespace cb::formats;
using build::bios_image::make;

// What `extract` writes from the tests' BIOS update.
void take_apart(const std::filesystem::path& folder) {
    fs::write_file(folder / "update.exe", dell_test::updater());
    auto volume = dell_bios::DellBiosVolume::try_open(folder / "update.exe");
    for (const auto& e : volume->files()) {
        const std::filesystem::path to = folder / fs::from_text(e.path);
        if (e.is_dir) {
            fs::make_dirs(to);
        } else {
            fs::write_file(to, volume->read(e));
        }
    }
}

}  // namespace

CB_TEST("build.bios_image.the_folder_gives_the_chip_again", [] {
    const fs::ScopedTempDir dir("cb_bios_image");
    take_apart(dir.path());
    CB_CHECK(build::bios_image::is_folder(dir.path()) && !build::bios_image::is_folder(dir.path() / "blocks"));
    CB_CHECK(make(dir.path()).rom == dell_test::chip_image() && make(dir.path()).changes.empty());

    fs::write_file(dir.path() / "blocks/05-30.bin", to_bytes("new"));
    png::Image image = png::decode(fs::read_file(dir.path() / "pictures/1a.png"));
    std::swap(image.pixel(0, 0)[0], image.pixel(0, 0)[2]);   // red to blue
    fs::write_file(dir.path() / "pictures/1a.png", png::encode(image));
    const build::bios_image::Made made = make(dir.path());
    CB_CHECK_EQ(made.changes.size(), 2u);
    const auto blocks = dell_bios::read_blocks(made.rom);
    CB_CHECK_EQ(blocks.size(), 6u);
    CB_CHECK(blocks[5].id == 0x30 && blocks[5].data == to_bytes("new"));
    CB_CHECK(dell_bios::picture(blocks[4].data)->rgba == image.rgba);

    fs::write_file(dir.path() / "blocks/04-1a.bin", to_bytes("other"));   // the picture and its block both changed
    CB_CHECK_THROWS_AS(UsageError, (void)make(dir.path()));
});

CB_TEST("build.bios_image.files_that_do_not_say_their_place", [] {
    const fs::ScopedTempDir dir("cb_bios_image_names");
    take_apart(dir.path());
    fs::write_file(dir.path() / "blocks/notes.bin", to_bytes("x"));
    CB_CHECK_THROWS_AS(UsageError, (void)make(dir.path()));
    std::filesystem::remove(dir.path() / "blocks/notes.bin");
    fs::write_file(dir.path() / "blocks/04-1b.bin", to_bytes("x"));
    CB_CHECK_THROWS_AS(UsageError, (void)make(dir.path()));
});

CB_TEST("build.bios_image.uefi_firmware_from_its_folder", [] {
    const fs::ScopedTempDir dir("cb_uefi_image");
    const std::filesystem::path rom = dir.path() / "chip.rom", folder = dir.path() / "parts";
    fs::write_file(rom, uefi_test::image());
    auto volume = uefi::UefiVolume::try_open(rom);
    std::string program;
    for (const auto& e : volume->files()) {
        if (e.is_dir) {
            fs::make_dirs(folder / fs::from_text(e.path));
            continue;
        }
        fs::write_file(folder / fs::from_text(e.path), volume->read(e));
        if (e.path.starts_with("programs/dxe/")) program = e.path;
    }
    CB_CHECK(!program.empty());
    CB_CHECK(make(folder, rom).rom == uefi_test::image() && make(folder, rom).changes.empty());

    Bytes changed = fs::read_file(folder / program);
    changed[0x200] ^= 1;
    fs::write_file(folder / program, changed);
    const build::bios_image::Made made = make(folder, rom);
    CB_CHECK_EQ(made.changes.size(), 1u);
    fs::write_file(dir.path() / "new.rom", made.rom);
    auto again = uefi::UefiVolume::try_open(dir.path() / "new.rom");
    bool found = false;
    for (const auto& e : again->files()) found = found || (!e.is_dir && e.path == program && again->read(e) == changed);
    CB_CHECK(found);

    fs::write_file(folder / "programs" / "mine.efi", changed);   // (not a part of the original)
    CB_CHECK_THROWS_AS(UsageError, (void)make(folder, rom));
    CB_CHECK_THROWS_AS(UsageError, (void)make(folder, folder / program));
});
