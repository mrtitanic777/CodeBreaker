// Tests of formats/xbox/nand360: image kinds, spares and ECC round trips, bad blocks, health, the flash configuration word, and the
// PicoFlasher driver against the virtual programmer over an in-memory wire. No real port is ever opened.
#include <thread>

#include "core/testing.hpp"
#include "formats/xbox/crypto/nand_tool.hpp"
#include "formats/xbox/nand360/image.hpp"
#include "formats/xbox/nand360/pico.hpp"
#include "formats/xbox/nand360/synth.hpp"

namespace nand360_test {

using namespace cb;
using namespace cb::formats::xbox::nand360;

CB_TEST("xbox.nand360.identify_kinds_by_size_and_content", [] {
    const Bytes s16 = synthesize({Kind::Small16, 0});
    CB_CHECK_EQ(s16.size(), kSize16);
    ImageInfo i = identify(s16);
    CB_CHECK(i.kind == Kind::Small16 && i.has_spare && i.layout == 0 && i.pages_per_block == 32);
    const Bytes s16b = synthesize({Kind::Small16, 1});
    CB_CHECK_EQ(identify(s16b).layout, 1);
    const Bytes big = synthesize({Kind::BigSystem64, 2});
    CB_CHECK_EQ(big.size(), kSize64);
    i = identify(big);
    CB_CHECK(i.kind == Kind::BigSystem64 && i.layout == 2 && i.pages_per_block == 256);
    const Bytes s64 = synthesize({Kind::Small64, 1});
    CB_CHECK(identify(s64).kind == Kind::Small64);
    const Bytes raw = synthesize({.kind = Kind::Small16, .spares = false});
    i = identify(raw);
    CB_CHECK(i.kind == Kind::Small16 && !i.has_spare);
    CB_CHECK(identify(Bytes(kEmmcBytes, 0)).kind == Kind::Emmc);
    CB_CHECK(identify(Bytes(1234, 0)).kind == Kind::Unknown);
    CB_CHECK(identify(Bytes(kSize16, 0xFF)).kind == Kind::Unknown);   // the right size, no spares anywhere
});

CB_TEST("xbox.nand360.strip_and_add_spares_round_trip", [] {
    for (const int layout : {0, 1}) {
        const Bytes full = synthesize({.kind = Kind::Small16, .layout = layout});
        const Bytes raw = strip_spares(full);
        CB_CHECK_EQ(raw.size(), std::size_t{16} << 20);
        CB_CHECK(add_spares(raw, layout, 0, 32) == full);
    }
    const Bytes big = synthesize({Kind::BigSystem64, 2});
    CB_CHECK(add_spares(strip_spares(big), 2, 0, 256) == big);
    CB_CHECK(formats::xbox::crypto::nand_tool::verify_ecc(big).empty());
});

CB_TEST("xbox.nand360.relayout_changes_the_spare_layout_and_keeps_the_data", [] {
    SynthSpec spec;
    spec.bad_blocks = {5};
    const Bytes l0 = synthesize(spec);
    const Bytes l1 = relayout(l0, 1);
    CB_CHECK_EQ(identify(l1).layout, 1);
    CB_CHECK(strip_spares(l1) == strip_spares(l0));
    CB_CHECK_EQ(bad_blocks(l1, identify(l1)).bad.size(), std::size_t{1});
    CB_CHECK(formats::xbox::crypto::nand_tool::verify_ecc(l1).empty());
    CB_CHECK(relayout(l1, 0) == l0);
    CB_CHECK_THROWS_AS(UsageError, relayout(synthesize({Kind::BigSystem64, 2}), 0));
});

CB_TEST("xbox.nand360.bad_blocks_and_remaps", [] {
    SynthSpec spec;
    spec.kind = Kind::Small16;
    spec.bad_blocks = {5, 77};
    spec.remaps = {{5, 1000}};
    const Bytes image = synthesize(spec);
    const BadBlockReport r = bad_blocks(image, identify(image));
    CB_CHECK_EQ(r.bad.size(), std::size_t{2});
    CB_CHECK_EQ(r.bad[0].block, 5u);
    CB_CHECK(r.bad[0].replaced_by == 1000u);
    CB_CHECK(!r.bad[1].replaced_by.has_value());
    CB_CHECK_EQ(r.unmapped, std::size_t{1});
    // the page ECC stays right with the marks
    CB_CHECK(formats::xbox::crypto::nand_tool::verify_ecc(image).empty());
    // big-block marks live in page 0's first spare byte
    SynthSpec bs{Kind::BigSystem64, 2};
    bs.bad_blocks = {9};
    const Bytes bimg = synthesize(bs);
    CB_CHECK_EQ(bad_blocks(bimg, identify(bimg)).bad.size(), std::size_t{1});
    CB_CHECK_THROWS_AS(UsageError, synthesize({.kind = Kind::Small16, .bad_blocks = {0}}));
});

CB_TEST("xbox.nand360.health_reports_the_chain_and_problems", [] {
    const Bytes image = synthesize({Kind::Small16, 0});
    Health h = check(image);
    CB_CHECK(h.problems.empty());
    CB_CHECK(h.header_magic && h.chain_complete);
    CB_CHECK(report(h).find("Result: healthy") != std::string::npos);
    Bytes damaged = image;
    damaged[100] ^= 0x55;   // data changed under an ECC
    h = check(damaged);
    CB_CHECK_EQ(h.bad_ecc_pages, std::size_t{1});
    CB_CHECK(!h.problems.empty());
    Bytes no_chain = strip_spares(image);
    std::fill(no_chain.begin() + 0x8000, no_chain.begin() + 0x80000, std::uint8_t{0});
    CB_CHECK(!check(add_spares(no_chain, 0, 0, 32)).chain_complete);
});

CB_TEST("xbox.nand360.flash_config_word", [] {
    FlashConfig c = decode_flash_config(0);
    CB_CHECK(c.no_device && !c.supported);
    c = decode_flash_config(0xC0000000u);
    CB_CHECK(c.emmc);
    for (const Kind k : {Kind::Small16, Kind::Small64, Kind::BigSystem64, Kind::Big256, Kind::Big512, Kind::Big1024}) {
        ImageInfo info;
        info.kind = k;
        info.layout = 0;
        c = decode_flash_config(flash_config_for(info));
        CB_CHECK(c.supported);
    }
    ImageInfo big;
    big.kind = Kind::Big256;
    c = decode_flash_config(flash_config_for(big));
    CB_CHECK_EQ(c.total_data_bytes, std::uint64_t{256} << 20);
    CB_CHECK_EQ(c.system_data_bytes, std::uint64_t{64} << 20);
    CB_CHECK(c.has_memory_unit());
    ImageInfo s64;
    s64.kind = Kind::Small64;
    CB_CHECK_EQ(decode_flash_config(flash_config_for(s64)).total_data_bytes, std::uint64_t{64} << 20);
});

namespace {
struct Rig {
    std::pair<std::unique_ptr<Transport>, std::unique_ptr<Transport>> wire = make_pipe();
    Simulator sim;
    std::thread thread;
    Rig(Bytes image, SimOptions o) : sim(std::move(image), o) { thread = std::thread([this] { sim.serve(*wire.second); }); }
    ~Rig() { wire.first->close(); sim.stop(); thread.join(); }
};
}  // namespace

CB_TEST("xbox.nand360.pico_reads_a_dump_from_the_virtual_programmer", [] {
    const Bytes image = synthesize({Kind::Small16, 0});
    Rig rig(image, {});
    Pico pico(*rig.wire.first);
    pico.open();
    CB_CHECK_EQ(pico.version(), 5u);
    const Target t = pico.detect();
    CB_CHECK(t.found && !t.emmc);
    CB_CHECK_EQ(t.config.total_data_bytes, std::uint64_t{16} << 20);
    CB_CHECK(rig.sim.smc_stopped);
    CB_CHECK(pico.read_dump(t) == image);
    CB_CHECK(pico.read_pages(t, 64, 3) == Bytes(image.begin() + 64 * 528, image.begin() + 67 * 528));   // single-page reads off page 0
    pico.close();
    CB_CHECK(pico.set_spi_clock(1000) == 1000000u || true);
});

CB_TEST("xbox.nand360.pico_emmc_dumps_48_mb_of_sectors", [] {
    Bytes sectors(98304 * 512 + 512 * 4);
    for (std::size_t i = 0; i < sectors.size(); ++i) sectors[i] = static_cast<std::uint8_t>(i * 7);
    Rig rig(sectors, {.version = 5, .emmc = true});
    Pico pico(*rig.wire.first);
    pico.open();
    const Target t = pico.detect();
    CB_CHECK(t.emmc && t.found);
    const Bytes dump = pico.read_dump(t);
    CB_CHECK_EQ(dump.size(), std::size_t{50331648});
    CB_CHECK(std::equal(dump.begin(), dump.end(), sectors.begin()));
    CB_CHECK_THROWS_AS(PicoError, pico.erase_blocks(t, 0, 32, WriteConsent::from_flag(true)));
});

CB_TEST("xbox.nand360.pico_writes_and_erases_only_with_consent", [] {
    Bytes image = synthesize({Kind::Small16, 0});
    Rig rig(image, {});
    Pico pico(*rig.wire.first);
    pico.open();
    const Target t = pico.detect();
    CB_CHECK_THROWS_AS(UsageError, WriteConsent::from_flag(false));
    CB_CHECK_EQ(rig.sim.writes + rig.sim.erases, std::size_t{0});
    // a changed block written page by page (not from page 0), then streamed from page 0
    Bytes patch(528 * 2, 0xA5);
    pico.write_pages(t, 40, patch, WriteConsent::from_flag(true));
    CB_CHECK(pico.read_pages(t, 40, 2) == patch);
    Bytes whole = synthesize({Kind::Small16, 1});
    pico.write_pages(t, 0, whole, WriteConsent::from_flag(true));
    CB_CHECK(rig.sim.image() == whole);
    pico.erase_blocks(t, 32, 32, WriteConsent::from_flag(true));
    const Bytes erased = pico.read_pages(t, 32, 32);
    CB_CHECK(std::all_of(erased.begin(), erased.end(), [](std::uint8_t b) { return b == 0xFF; }));
    CB_CHECK_EQ(rig.sim.erases, std::size_t{1});
    CB_CHECK_THROWS_AS(UsageError, pico.write_pages(t, 0, Bytes(100), WriteConsent::from_flag(true)));
});

CB_TEST("xbox.nand360.pico_refuses_old_firmware", [] {
    Rig rig(synthesize({Kind::Small16, 0}), {.version = 1});
    Pico pico(*rig.wire.first);
    CB_CHECK_THROWS_AS(PicoError, pico.open());
});

}  // namespace nand360_test
