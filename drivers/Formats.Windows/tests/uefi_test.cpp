// Tests of formats/uefi.hpp and formats/amd_psp.hpp on firmware made for them (uefi_test_image.hpp).
#include "formats/uefi.hpp"

#include <algorithm>
#include <format>
#include <string>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "formats/detect.hpp"
#include "formats/uefi_test_image.hpp"

namespace {

using namespace cb;
using namespace cb::formats;
using namespace cb::formats::uefi_test;

const uefi::Node* find_node(const std::vector<uefi::Node>& nodes, std::string_view guid) {
    for (const uefi::Node& n : nodes) {
        if (n.guid == guid) return &n;
        if (const uefi::Node* inside = find_node(n.children, guid)) return inside;
    }
    return nullptr;
}

// An AMD directory with its checksum.
Bytes psp_directory(std::string_view mark, const Bytes& entries, std::uint32_t count) {
    Bytes d = to_bytes(mark);
    d.resize(16);
    put(d, 8, count, 4);
    append(d, entries);
    std::uint32_t a = 0xFFFF, b = 0xFFFF;   // Fletcher-32
    for (std::size_t k = 8; k < d.size(); k += 2) {
        a = (a + (d[k] | d[k + 1] << 8)) % 0xFFFF;
        b = (b + a) % 0xFFFF;
    }
    put(d, 4, (b == 0 ? 0xFFFF : b) << 16 | (a == 0 ? 0xFFFF : a), 4);
    return d;
}

}  // namespace

CB_TEST("formats.uefi.an_image_is_read_through_every_level", [] {
    const Bytes chip = image();
    CB_CHECK_EQ(uefi::find(chip).value_or(0), 0x1000u);
    const uefi::Image read = uefi::read(chip);
    CB_CHECK_EQ(read.problems, 0u);
    CB_CHECK_EQ(read.volumes, 3u);
    CB_CHECK_EQ(read.files, 5u);
    CB_CHECK_EQ(read.nodes.size(), 3u);
    CB_CHECK(read.nodes[0].kind == uefi::Kind::Padding && read.nodes[0].data.size() == 0x1000);
    CB_CHECK_EQ(read.nodes[2].offset, 0x3000u);

    CB_CHECK_EQ(read.programs.size(), 2u);
    const uefi::Program& driver = read.programs[0];
    CB_CHECK_EQ(driver.name, std::string("Setup"));
    CB_CHECK_EQ(driver.guid, std::string(kDriver));
    CB_CHECK_EQ(driver.version, std::string("1.2 (build 7)"));
    CB_CHECK_EQ(driver.depends, std::string(kNeeded) + " and not true");
    CB_CHECK(driver.data == program() && driver.machine == 0x8664 && !driver.from_te);
    CB_CHECK_EQ(read.programs[1].name, std::string(kPei));   // (it has no name of its own)
    CB_CHECK(read.programs[1].from_te);

    const uefi::Node* setup = find_node(read.nodes, kDriver);
    CB_CHECK(setup != nullptr && setup->unpacked && setup->name == "driver Setup");
});

CB_TEST("formats.uefi.the_variables_with_their_newest_values", [] {
    const uefi::Image read = uefi::read(image());
    CB_CHECK_EQ(read.variables.size(), 2u);
    CB_CHECK_EQ(read.variables[0].name, std::string("Setup"));
    CB_CHECK_EQ(read.variables[0].guid, std::string(kOwner));
    CB_CHECK(read.variables[0].current && read.variables[0].data == (Bytes{9, 8, 7}));
    CB_CHECK_EQ(read.variables[1].name, std::string("Gone"));
    CB_CHECK(!read.variables[1].current && read.variables[1].data == Bytes{5});

    // EDK2's store
    Bytes record(60, 0);
    put(record, 0, 0x55AA, 2);
    record[2] = 0x3F;
    put(record, 4, 7, 4);
    const Bytes name = wide("Boot");
    put(record, 36, name.size(), 4);
    put(record, 40, 3, 4);
    const Bytes owner = guid(kOwner);
    std::copy(owner.begin(), owner.end(), record.begin() + 44);
    append(record, name);
    append(record, Bytes{4, 5, 6});
    Bytes store = guid("aaf32c78-947b-439a-a180-2e144ec37792");
    store.resize(28);
    put(store, 16, 0x800, 4);
    store[20] = 0x5A;
    store[21] = 0xFE;
    append(store, record);
    store.resize(0x800, 0xFF);
    const uefi::Image edk = uefi::read(volume({store}, 0x1000, "fff12b8d-7696-4c8b-a985-2747075b4f50"));
    CB_CHECK_EQ(edk.variables.size(), 1u);
    CB_CHECK(edk.variables[0].name == "Boot" && edk.variables[0].attributes == 7 && edk.variables[0].current && edk.variables[0].data == (Bytes{4, 5, 6}));
    CB_CHECK_EQ(edk.variables[0].guid, std::string(kOwner));
});

CB_TEST("formats.uefi.a_te_program_is_the_pe_file_it_was", [] {
    CB_CHECK(uefi::pe_of_te(te_program()) == program());
    Bytes te = te_program();
    put(te, 6, 0x80, 2);
    CB_CHECK_THROWS_AS(FormatError, (void)uefi::pe_of_te(te));   // (no room for the headers)
    CB_CHECK_THROWS_AS(FormatError, (void)uefi::pe_of_te(ByteView(te).first(60)));
    CB_CHECK_THROWS_AS(FormatError, (void)uefi::pe_of_te(program()));
});

CB_TEST("formats.uefi.dependencies_in_words", [] {
    const Bytes a = guid(kNeeded), b = guid(kOwner);
    const std::string na(kNeeded), nb(kOwner);
    const auto text = [](const Bytes& e) { return uefi::dependency_text(e).value_or("(damaged)"); };
    CB_CHECK_EQ(text({0x06, 0x08}), std::string("true"));
    CB_CHECK_EQ(text(joined({Bytes{2}, a, Bytes{2}, b, Bytes{4, 7, 3, 8}})), "(" + na + " or " + nb + ") and false");
    CB_CHECK_EQ(text(joined({Bytes{2}, a, Bytes{2}, b, Bytes{3, 5, 8}})), "not (" + na + " and " + nb + ")");
    CB_CHECK_EQ(text(joined({Bytes{1}, a, Bytes{8}})), "to run after " + na);
    for (const Bytes& bad : {Bytes{}, Bytes{0x03, 0x08}, Bytes{0x06}, Bytes{0x06, 0x06, 0x08}, Bytes{0x02, 1, 2}, Bytes{0x77}}) CB_CHECK_EQ(text(bad), std::string("(damaged)"));
});

CB_TEST("formats.uefi.what_is_damaged_is_kept_and_named", [] {
    const Bytes whole = image();
    // cut short anywhere, it is still read, or refused with an error of the format
    for (std::size_t size = 0; size < whole.size(); size += 61) {
        try {
            (void)uefi::read(ByteView(whole).first(size));
        } catch (const FormatError&) {
        }
    }
    // each byte of the second volume changed: never another exception
    for (std::size_t at = 0x1000; at < 0x3000; at += 7) {
        Bytes changed = whole;
        changed[at] ^= 0xFF;
        try {
            (void)uefi::read(changed);
        } catch (const FormatError&) {
        }
    }
    CB_CHECK_THROWS_AS(FormatError, (void)uefi::read(Bytes(4096, 0xFF)));

    // a packed section whose method is not known: its bytes stay, and the next file is read
    const Bytes chip = volume({file(kPicture, 0x0B, guided("99999999-2222-3333-4444-555555555555", Bytes(40, 3))), file(kDriver, 0x07, section(0x10, program()), true)}, 0x1000);
    uefi::Image read = uefi::read(chip);
    CB_CHECK_EQ(read.problems, 1u);
    CB_CHECK_EQ(read.programs.size(), 1u);
    CB_CHECK_EQ(find_node(read.nodes, "99999999-2222-3333-4444-555555555555")->data.size(), 60u);
    Bytes wrong = chip;   // a byte of the driver's code
    const auto code = std::find(wrong.begin() + 0x200, wrong.end(), std::uint8_t{0xC3});
    *code = 0x90;
    read = uefi::read(wrong);
    CB_CHECK_EQ(find_node(read.nodes, kDriver)->problems.at(0), std::string("its checksum is wrong"));
    CB_CHECK_EQ(read.programs.size(), 1u);
});

CB_TEST("formats.uefi.intels_regions_and_a_capsule", [] {
    Bytes chip(0x5000, 0xFF);
    put(chip, 0x10, 0x0FF0A55A, 4);
    put(chip, 0x14, 0x00040000, 4);                                // the regions at 40h
    for (std::size_t k = 0; k < 9; ++k) put(chip, 0x40 + 4 * k, 0x00007FFF, 4);   // (none)
    put(chip, 0x40, 0x00000000, 4);                                // the descriptor: block 0
    put(chip, 0x44, 0x00040002, 4);                                // BIOS: blocks 2 to 4
    put(chip, 0x48, 0x00010001, 4);                                // management engine: block 1
    chip[0x1000] = 0x77;
    const Bytes v = volume({file(kDriver, 0x07, section(0x10, program()))}, 0x2000);
    std::copy(v.begin(), v.end(), chip.begin() + 0x2000);
    Bytes capsule = guid("3b6686bd-0d76-4030-b70e-b5519e2fc5a0");
    capsule.resize(32);
    put(capsule, 16, 32, 4);
    const uefi::Image read = uefi::read(joined({capsule, chip}));
    std::string names;
    for (const uefi::Node& n : read.nodes) names += std::format("{} {:x}; ", n.name, n.offset);
    CB_CHECK_EQ(names, std::string("header: EFI capsule 0; region: flash descriptor 20; region: management engine 1020; volume (FFS2) 2020; between the volumes 4020; "));
});

CB_TEST("formats.uefi.an_image_as_files", [] {
    fs::ScopedTempDir dir("uefi-test");
    const std::filesystem::path path = dir.path() / "CHIP.ROM";
    fs::write_file(path, image());
    CB_CHECK_EQ(detect::identify(path).at(0).format, std::string("UEFI firmware"));
    auto volume = uefi::UefiVolume::try_open(path);
    CB_CHECK(volume.has_value());
    std::string names;
    for (const media::Entry& e : volume->files()) {
        names += e.path + (e.is_dir ? "/ " : " ");
        CB_CHECK_EQ(volume->read(e).size(), e.size);
    }
    const std::string pei(kPei), picture(kPicture), owner(kOwner);
    CB_CHECK_EQ(names, "contents.txt programs/ programs/dxe/ programs/dxe/Setup.efi programs/pei/ programs/pei/" + pei + ".efi other/ other/00000000-between the volumes.bin " +
                           "files/ files/" + picture + "/ files/" + picture + "/00003320-19.png other/00003350-2 variables.bin variables/ variables/00003350/ " +
                           "variables/00003350/Setup-" + owner + ".bin variables/00003350/old/ variables/00003350/old/Gone-" + owner + ".bin ");
    fs::write_file(path, Bytes(5000, 1));
    CB_CHECK(!uefi::UefiVolume::try_open(path));
});

CB_TEST("formats.amd_psp.directories_and_their_entries", [] {
    // three entries: a value, a packed program behind the directory, one outside the image
    Bytes entries(48, 0);
    entries[0] = 0x0B;
    put(entries, 4, 0xFFFFFFFF, 4);
    put(entries, 8, 0x1234, 8);
    const Bytes code(3000, 0x5A), packed = deflate::compress(code);
    entries[16] = 0x08;
    entries[17] = 1;
    put(entries, 20, 0x100 + packed.size(), 4);
    put(entries, 24, 0x8000000000000100, 8);   // (from the directory)
    entries[32] = 0x01;
    put(entries, 36, 0x100, 4);
    put(entries, 40, 0xFF800000, 8);
    Bytes chip(0x20, 0xFF);
    append(chip, psp_directory("$PSP", entries, 3));
    chip.resize(0x120, 0xFF);
    Bytes head(0x100, 0);
    std::copy_n("$PS1", 4, head.begin() + 0x10);
    put(head, 0x48, 1, 4);
    put(head, 0x54, packed.size(), 4);
    put(head, 0x60, 0x004C2D07, 4);
    append(chip, head);
    append(chip, packed);
    const std::vector<amd_psp::Directory> found = amd_psp::directories(chip);
    CB_CHECK_EQ(found.size(), 1u);
    CB_CHECK_EQ(found[0].offset, 0x20u);
    const std::vector<amd_psp::Entry>& e = found[0].entries;
    CB_CHECK_EQ(e.size(), 3u);
    CB_CHECK(e[0].is_value && e[0].location == 0x1234);
    CB_CHECK(e[1].present && e[1].packed && e[1].offset == 0x120 && e[1].data == code);
    CB_CHECK_EQ(e[1].version, std::string("0.4C.2D.7"));
    CB_CHECK_EQ(amd_psp::type_name(found[0], e[1].type), std::string("SMU firmware"));
    CB_CHECK(!e[2].present && e[2].problem == "outside the image");
    chip[0x31] ^= 1;   // (its checksum)
    CB_CHECK(amd_psp::directories(chip).empty());
});
CB_TEST("formats.amd_psp.a_microcode_patch_tells_which_chip_it_is_for", [] {
    // A raw patch header: the date reads MMDDYYYY in hex (bytes 26 20 20 06 -> year 2026, day 20, month 06), a patch id, and the
    // equivalence id 0xB441 that stands for CPUID 0x00B40F41.
    Bytes raw(0x40, 0);
    raw[0] = 0x26; raw[1] = 0x20; raw[2] = 0x20; raw[3] = 0x06;
    put(raw, 0x04, 0x0B40410E, 4);
    put(raw, 0x18, 0xB441, 2);
    const auto m = amd_psp::microcode(raw);
    CB_CHECK(m.has_value());
    CB_CHECK_EQ(m->date, std::string("2026-06-20"));
    CB_CHECK_EQ(m->patch_id, 0x0B40410Eu);
    CB_CHECK_EQ(m->equivalent, 0xB441u);
    CB_CHECK_EQ(m->cpuid, 0x00B40F41u);
    CB_CHECK(m->family == 0x1A && m->model == 0x44 && m->stepping == 1);
    CB_CHECK_EQ(m->codename, std::string("Granite Ridge"));
    CB_CHECK_EQ(m->processor, std::string("Granite Ridge (Ryzen 9000 desktop)"));
    CB_CHECK(!m->is_signed);

    // The same header inside a $PS1 signing wrapper, for a Zen 4 Raphael chip (bytes 24 20 10 11 -> 2024, day 10, month 11).
    Bytes signed_(0x140, 0);
    std::copy_n("$PS1", 4, signed_.begin() + 0x10);
    signed_[0x100] = 0x24; signed_[0x101] = 0x20; signed_[0x102] = 0x10; signed_[0x103] = 0x11;
    put(signed_, 0x118, 0xA612, 2);
    const auto s = amd_psp::microcode(signed_);
    CB_CHECK(s.has_value() && s->is_signed);
    CB_CHECK_EQ(s->date, std::string("2024-11-10"));
    CB_CHECK(s->family == 0x19 && s->model == 0x61 && s->stepping == 2);
    CB_CHECK_EQ(s->codename, std::string("Raphael"));

    // Not a patch header: an impossible date, and too few bytes.
    Bytes bad(0x40, 0xFF);
    CB_CHECK(!amd_psp::microcode(bad).has_value());
    CB_CHECK(!amd_psp::microcode(Bytes(8, 0)).has_value());
});
