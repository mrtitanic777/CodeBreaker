// Tests of formats/dell_bios.hpp on a BIOS update made for it (dell_test_image.hpp).
#include "formats/dell_bios.hpp"

#include <string>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "formats/dell_test_image.hpp"
#include "formats/detect.hpp"

namespace {

using namespace cb;
using namespace cb::formats;

using namespace cb::formats::dell_test;

}  // namespace

CB_TEST("formats.dell_bios.every_code_of_the_packing", [] {
    const auto text = [](std::initializer_list<std::uint8_t> in) {
        const std::optional<Bytes> out = dell_bios::unpack(Bytes(in));
        return out ? std::string(as_text(*out)) : std::string("(not packed)");
    };
    CB_CHECK_EQ(text({0x20, 'a', 'b', 'c'}), std::string("abc"));                       // 2+1 bytes as they are
    CB_CHECK_EQ(text({0x20, 'a', 'b', 'c', 0xE0, 2}), std::string("abcccc"));           // the last again, 2+1 times
    CB_CHECK_EQ(text({0x20, 'a', 'b', 'c', 0x03, 2}), std::string("abcabca"));          // 3+1 from 2+1 back, over itself
    CB_CHECK_EQ(text({0x20, 'a', 'b', 'c', 0x1F, 1, 0}), std::string("abcbcb"));        // 1+2 from 1+1 back
    Bytes long_run = {0xF0, 5};
    for (char c = 'a'; c < 'a' + 20; ++c) long_run.push_back(static_cast<std::uint8_t>(c));
    CB_CHECK_EQ(std::string(as_text(*dell_bios::unpack(long_run))), std::string("abcdefghijklmnopqrst"));   // 15+5 as they are

    // the far copies: 12 bits of distance in the short form, 14 in the long one, with 6 bits of count
    Bytes far = {0x00, 'x', 0xE0, 255, 0xE0, 255, 0x10, 'y', 'z', 0x21, 0x02};   // 1+1 from 202h+1 back: the first bytes
    std::optional<Bytes> out = dell_bios::unpack(far);
    CB_CHECK(out && out->size() == 517 && out->back() == 'x');
    far = {0x00, 'q', 0x00, 'x', 0xE0, 255, 0xE0, 255, 0x0F, 0x01, 0x02 << 2 | 1};   // 10h+2 from 201h+1 back
    out = dell_bios::unpack(far);
    CB_CHECK(out && out->size() == 514 + 18 && (*out)[514] == 'q' && (*out)[515] == 'x');

    CB_CHECK_EQ(text({0x15, 0xFF}), std::string("(not packed)"));       // from before the beginning
    CB_CHECK_EQ(text({0x20, 'a', 'b'}), std::string("(not packed)"));   // cut short
    CB_CHECK_EQ(text({0x00, 'a', 0x1F, 0}), std::string("(not packed)"));
});

CB_TEST("formats.dell_bios.an_update_is_read", [] {
    const Bytes file = updater();
    CB_CHECK_EQ(dell_bios::find(file).value_or(0), 0x400u);
    const std::optional<dell_bios::Bios> bios = dell_bios::open(file);
    CB_CHECK(bios.has_value());
    CB_CHECK_EQ(bios->version, std::string("A07"));
    CB_CHECK_EQ(bios->model, std::string("Dimension 9999"));
    CB_CHECK(bios->rom == chip_image());
    CB_CHECK_EQ(bios->blocks.size(), 5u);
    CB_CHECK(bios->blocks[0].packed && bios->blocks[0].data.size() == 0x8000);
    CB_CHECK(dell_bios::is_option_rom(bios->blocks[2].data) && bios->blocks[2].data == option_rom());
    CB_CHECK(!bios->blocks[3].packed && bios->blocks[3].id == 0x15 && bios->blocks[3].data == kStored);
    const auto picture = dell_bios::picture(bios->blocks[4].data);
    CB_CHECK(picture && picture->width == 3 && picture->height == 2);
    CB_CHECK((picture->rgba == Bytes{255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 0, 255, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255}));
    CB_CHECK_EQ(detect::identify(file, "x.exe").front().format, std::string("Dell BIOS update"));
});

CB_TEST("formats.dell_bios.what_is_none_and_what_is_damaged", [] {
    Bytes file = updater();
    file[0x400] = 'd';
    CB_CHECK(!dell_bios::find(file) && !dell_bios::open(file));
    CB_CHECK_EQ(detect::identify(file, "x.exe").front().format, std::string("PE executable"));
    CB_CHECK(!dell_bios::find(ByteView(updater()).first(0x404)));
    CB_CHECK(!dell_bios::find(ByteView()));
    CB_CHECK_THROWS_AS(FormatError, (void)dell_bios::open(updater(200)));
    CB_CHECK_THROWS_AS(FormatError, (void)dell_bios::read_blocks(Bytes(64, 0xFF)));
    CB_CHECK_THROWS_AS(FormatError, (void)dell_bios::read_blocks(Bytes{9, 0, 1, 0, 'a'}));   // a block longer than the image
    Bytes cut = small_picture();
    cut.resize(cut.size() - 4);
    CB_CHECK(!dell_bios::picture(cut));
    Bytes rom = option_rom();
    rom[9] ^= 1;
    CB_CHECK(!dell_bios::is_option_rom(rom));
});

CB_TEST("formats.dell_bios.code_as_a_dos_program", [] {
    const Bytes code(33, 0x90);
    const std::uint16_t entries[] = {3, 0x20};
    const Bytes program = dell_bios::as_dos_program(code, entries);
    const auto head = detect::dos_header(program);
    CB_CHECK(head.has_value());
    CB_CHECK_EQ(head->load_size, program.size() - head->header_size);
    CB_CHECK_EQ(head->cs, 3u);   // the segment behind the code's three paragraphs
    CB_CHECK_EQ(head->relocation_entries.size(), 2u);
    for (std::size_t k = 0; k < 2; ++k) {
        const auto& r = head->relocation_entries[k];
        const std::size_t at = head->header_size + r.segment * 16u + r.offset;   // the segment of a far call
        CB_CHECK_EQ(program[at - 3], 0x9A);
        CB_CHECK_EQ(program[at - 2] | program[at - 1] << 8, int{entries[k]});
        CB_CHECK_EQ(program[at] | program[at + 1] << 8, 0);
    }
});

CB_TEST("formats.dell_bios.an_update_as_files", [] {
    fs::ScopedTempDir dir("dell-bios-test");
    const std::filesystem::path path = dir.path() / "D9999A07.EXE";
    const Bytes file = updater();
    fs::write_file(path, file);
    auto volume = dell_bios::DellBiosVolume::try_open(path);
    CB_CHECK(volume.has_value());
    CB_CHECK_EQ(volume->label(), std::string("Dell Dimension 9999 A07"));
    std::string names;
    for (const media::Entry& e : volume->files()) {
        names += e.path + (e.is_dir ? "/ " : " ");
        CB_CHECK_EQ(volume->read(e).size(), e.size);
    }
    CB_CHECK_EQ(names, std::string("updater.exe bios.rom main-bios.exe option-rom-03.exe pictures/ pictures/1a.png blocks/ blocks/00-01.bin blocks/01-02.bin "
                                   "blocks/02-03.bin blocks/03-15.bin blocks/04-1a.bin "));
    CB_CHECK(volume->read(volume->files()[0]) == Bytes(file.begin(), file.begin() + 0x400));
    CB_CHECK_EQ(detect::dos_header(volume->read(volume->files()[2]))->relocation_entries.size(), 2u);   // (the interrupt that is a lone iret is left out)
    fs::write_file(path, Bytes(file.begin(), file.begin() + 0x400));
    CB_CHECK(!dell_bios::DellBiosVolume::try_open(path));
});
