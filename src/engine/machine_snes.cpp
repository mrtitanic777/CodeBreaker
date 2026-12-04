#include "engine/machine_snes.hpp"

#include <format>
#include <optional>
#include <map>
#include <memory>
#include <mutex>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "emulate/w65816.hpp"
#include "engine/lane_kit_shared.hpp"
#include "engine/lane_registry.hpp"
#include "engine/machine_lanes.hpp"
#include "emulate/cpu/pcode_cpu_w65816.hpp"
#include "formats/read.hpp"
#include "formats/snes.hpp"
#include "platforms/package.hpp"
#include "source/console_snes.hpp"
#include "source/console_writer.hpp"

// What `info` says of the lane's files (formats/detect.hpp), as it was written in formats/detect.cpp.
namespace cb::formats::detect {
namespace {
std::optional<std::vector<Detected>> info_snes(const DetectInput& in) {
    [[maybe_unused]] const auto [file, head, h4, size, name] = engine::lane_kit::detect_parts(in);
    if (name_ends_with(name, {".sfc", ".smc", ".swc", ".fig"})) {   // a Super Nintendo cartridge: an internal header at $7FC0 or $FFC0 that reads as one
        try {
            const formats::snes::Rom rom = formats::snes::parse(file);
            return one("Super Nintendo cartridge", std::format("\"{}\", {}, {} bytes{}, RESET ${:04X}", rom.title, formats::snes::to_string(rom.mapping), rom.data.size(),
                                                              rom.copier_header.empty() ? "" : " behind a 512-byte header", rom.emulation.reset), "snes", "reach");
        } catch (const FormatError&) {
        }
    }
    return std::nullopt;
}
}  // namespace
}  // namespace cb::formats::detect

namespace cb::engine {

namespace stdfs = std::filesystem;
namespace vl = verify::lanes;

namespace snes_lane_detail {
using lane_kit::fill_byte;
using lane_kit::at;

constexpr std::uint64_t kSteps = 20000;   // instructions a function may run in a comparison
constexpr std::size_t kCacheSize = 8;     // programs kept loaded: the original and the rebuilt one of a few modules

// The cartridge read once for each version of its file (a rebuilt program is a new file; the lane runs each function many times).
std::shared_ptr<const formats::snes::Rom> loaded_rom(const stdfs::path& path) {
    static lane_kit::LoadCache<formats::snes::Rom> cache(kCacheSize);
    std::error_code ec;
    const std::string stamp = std::format("{}:{}", stdfs::file_size(path, ec), stdfs::last_write_time(path, ec).time_since_epoch().count());
    const std::string key = fs::to_text(path);
    if (const auto hit = cache.find(key, stamp)) return hit;
    auto rom = std::make_shared<const formats::snes::Rom>(formats::snes::read(path));
    cache.put(key, rom, stamp);
    return rom;
}

vl::State snes_state(int a, int x, int y, int fill) { return {{"a", a}, {"x", x}, {"y", y}, {"fill", fill}}; }

vl::Effects snes_effects(const stdfs::path& path, std::uint32_t entry, const vl::State& state) {
    const std::shared_ptr<const formats::snes::Rom> rom = loaded_rom(path);
    emulate::w65816::Machine machine(*rom);
    if (const std::int64_t seed = at(state, "fill"); seed != 0) {
        for (std::size_t i = 0; i < machine.wram.size(); ++i) machine.wram[i] = fill_byte(i, seed);
    }
    emulate::w65816::Options options;
    options.a = static_cast<std::uint16_t>(at(state, "a"));
    options.x = static_cast<std::uint16_t>(at(state, "x"));
    options.y = static_cast<std::uint16_t>(at(state, "y"));
    options.native = (entry & source::console_writer::snes_code::kStartsNative) != 0;
    options.m16 = (entry & source::console_writer::snes_code::kStartsWith16BitAccumulator) != 0;
    options.x16 = (entry & source::console_writer::snes_code::kStartsWith16BitIndex) != 0;
    options.max_steps = kSteps;
    const emulate::w65816::Run run = emulate::pcode_cpu::run(machine, entry & source::console_writer::snes_code::kAddressMask, options);
    std::vector<std::string> io;
    for (const emulate::w65816::Access& x : run.io) {
        if (!lane_kit::add_line(io, x.text())) break;
    }
    const auto number = [](std::uint64_t v) { return vl::Effect(static_cast<std::int64_t>(v)); };
    return {vl::Effect(run.exit()), number(run.regs.a),  number(run.regs.x),  number(run.regs.y), number(run.regs.p), number(run.regs.s),
            number(run.regs.d),     number(run.regs.dbr), vl::Effect(Bytes(machine.wram.begin(), machine.wram.end())), vl::Effect(std::move(io))};
}

vl::Written written_by(const stdfs::path& module, const stdfs::path& out) {
    const source::image_writer::Written w = source::console_writer::reconstruct("snes", module, out);
    vl::Written r;
    r.source = w.source;
    r.functions = w.functions;
    r.linked = w.linked;
    r.notes = w.notes;
    r.same = w.same;
    if (w.built) r.built = *w.built;
    return r;
}

}  // namespace snes_lane_detail

vl::ImageLaneSpec snes_lane_spec() {
    namespace d = snes_lane_detail;
    vl::ImageLaneSpec spec;
    spec.kind = "snes";
    spec.rev = 1;
    spec.states = {d::snes_state(0, 0, 0, 0), d::snes_state(1, 2, 3, 1), d::snes_state(0x80, 0xFF, 0x7F, 2), d::snes_state(0x1234, 0x0102, 0x0304, 3)};
    spec.effects = d::snes_effects;
    spec.what = {"end", "A", "X", "Y", "P", "S", "D", "DBR", "RAM", "chip accesses"};
    spec.start = [](const vl::State& s) { return std::format("from A={:04X} X={:04X} Y={:04X}", d::at(s, "a"), d::at(s, "x"), d::at(s, "y")); };
    spec.writer = d::written_by;
    spec.key_digits = 8;   // the state a function starts in is above its 24-bit address
    return spec;
}

void register_snes_lane() {
    register_lane({
        .name = "snes",
        .platform = [] { return platforms::described("snes"); },
        .probe = [](const stdfs::path& p) { return formats::snes::probe(p); },
        .make_spec = snes_lane_spec,
        .detectors = {{.priority = 230, .detect = formats::detect::info_snes}},
        .program_extensions = {".sfc", ".smc"},
    });
}

}  // namespace cb::engine
