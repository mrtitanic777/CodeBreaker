// build/bios_image.cpp -- see bios_image.hpp.
#include "build/bios_image.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <map>
#include <optional>
#include <string_view>
#include <utility>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/text.hpp"
#include "formats/dell_bios.hpp"
#include "formats/png.hpp"
#include "formats/uefi.hpp"
#include "formats/uefi_write.hpp"

namespace cb::build::bios_image {

namespace stdfs = std::filesystem;
namespace bios = formats::dell_bios;

namespace {

// "25-30.bin": place 25 (decimal), id 30h. nullopt for every other name.
std::optional<std::pair<std::size_t, std::uint8_t>> place_and_id(std::string_view name) {
    const std::size_t dash = name.find('-');
    if (dash == std::string_view::npos || !name.ends_with(".bin")) return std::nullopt;
    const std::string_view first = name.substr(0, dash), second = name.substr(dash + 1, name.size() - dash - 5);
    std::size_t place = 0;
    std::uint8_t id = 0;
    const auto a = std::from_chars(first.data(), first.data() + first.size(), place);
    const auto b = std::from_chars(second.data(), second.data() + second.size(), id, 16);
    if (a.ec != std::errc{} || a.ptr != first.data() + first.size() || b.ec != std::errc{} || b.ptr != second.data() + second.size()) return std::nullopt;
    return std::pair{place, id};
}

// The name `extract` gives a block's picture: a second block with the same id has its place in it.
std::string picture_name(std::span<const bios::Block> blocks, std::size_t at) {
    const bool first = std::ranges::find(blocks, blocks[at].id, &bios::Block::id) == blocks.begin() + static_cast<std::ptrdiff_t>(at);
    return first ? std::format("{:02x}.png", blocks[at].id) : std::format("{:02x}-{:02}.png", blocks[at].id, at);
}

}  // namespace

bool is_folder(const stdfs::path& folder) {
    std::error_code ec;
    return stdfs::is_regular_file(folder / "bios.rom", ec) && stdfs::is_directory(folder / "blocks", ec);
}

Made make(const stdfs::path& folder) {
    const Bytes rom = fs::read_file(folder / "bios.rom");
    const std::vector<bios::Block> original = bios::read_blocks(rom);
    std::map<std::size_t, bios::Block> chain;
    for (const auto& file : stdfs::directory_iterator(folder / "blocks")) {
        const std::string name = fs::to_text(file.path().filename());
        const auto named = place_and_id(name);
        if (!named) throw UsageError(std::format("build: blocks/{}: a block is named for its place and its id, like 25-30.bin", name));
        bios::Block b;
        b.id = named->second;
        b.data = fs::read_file(file.path());
        b.packed = named->first >= original.size() || original[named->first].packed;
        if (!chain.emplace(named->first, std::move(b)).second) throw UsageError(std::format("build: two files in blocks/ are for place {}", named->first));
    }
    Made out;
    for (std::size_t k = 0; k < original.size(); ++k) {
        const auto it = chain.find(k);
        if (it == chain.end()) {
            out.changes.push_back(std::format("block {:02X}h left out", original[k].id));
            continue;
        }
        bios::Block& b = it->second;
        const bool changed = b.id != original[k].id || b.data != original[k].data;
        std::error_code ec;
        const std::string name = picture_name(original, k);
        if (const auto old = bios::picture(original[k].data); old && stdfs::is_regular_file(folder / "pictures" / name, ec)) {
            const formats::png::Image now = formats::png::decode(fs::read_file(folder / "pictures" / name));
            if (now.width != old->width || now.height != old->height || now.rgba != old->rgba) {
                if (changed) throw UsageError(std::format("build: block {:02X}h and its picture, pictures/{}, are both changed; put one of them back", b.id, name));
                b.data = bios::picture_block(now, original[k].data);
                out.changes.push_back(std::format("block {:02X}h: the picture pictures/{}", b.id, name));
                continue;
            }
        }
        if (changed) out.changes.push_back(std::format("block {:02X}h changed: {} bytes, {} before", b.id, b.data.size(), original[k].data.size()));
    }
    std::vector<bios::Block> blocks;
    for (auto& [place, b] : chain) {
        if (place >= original.size()) out.changes.push_back(std::format("block {:02X}h added: {} bytes", b.id, b.data.size()));
        blocks.push_back(std::move(b));
    }
    if (blocks.empty()) throw UsageError("build: blocks/ is empty");
    out.rom = bios::write_image(rom, blocks);
    out.room = bios::free_room(out.rom);
    return out;
}

Made make(const stdfs::path& folder, const stdfs::path& original) {
    namespace uefi = formats::uefi;
    auto volume = uefi::UefiVolume::try_open(original);
    if (!volume) throw UsageError(std::format("build: '{}' holds no UEFI firmware", fs::to_text(original)));
    const auto& files = volume->files();
    std::map<std::string, std::size_t> by_path;
    for (std::size_t k = 0; k < files.size(); ++k)
        if (!files[k].is_dir) by_path.emplace(text::lower(files[k].path), k);
    Made out;
    std::vector<uefi::Replacement> parts;
    for (const auto& file : stdfs::recursive_directory_iterator(folder)) {
        if (!file.is_regular_file()) continue;
        const stdfs::path relative = file.path().lexically_relative(folder);
        std::string name = fs::to_text(relative);
        std::ranges::replace(name, '\\', '/');
        if (name == "contents.txt") continue;   // (written by `extract`, about the rest)
        const auto it = by_path.find(text::lower(name));
        if (it == by_path.end()) {
            if (!relative.has_parent_path()) continue;   // (an image made before, a note)
            throw UsageError(std::format("build: {} is no part of '{}'; a part can be changed, not added", name, fs::to_text(original)));
        }
        const Bytes& before = volume->data(it->second);
        Bytes now = fs::read_file(file.path());
        if (now == before) continue;
        const auto& places = volume->places(it->second);
        if (places.empty())
            throw UsageError(std::format("build: {} was changed, and CodeBreaker cannot put it back: only programs and the files' sections can be (not single variables, what lies outside the volumes, or "
                                         "what AMD's security processor loads)",
                                         name));
        out.changes.push_back(std::format("{}: {} bytes, {} before{}", name, now.size(), before.size(), places.size() > 1 ? std::format(", in {} places", places.size()) : std::string()));
        for (const uefi::Place& place : places) parts.push_back({place, now});
    }
    std::ranges::sort(out.changes);
    uefi::Rewritten made = uefi::rewrite(fs::read_file(original), std::move(parts));
    out.rom = std::move(made.image);
    out.warnings = std::move(made.warnings);
    return out;
}

cli::Command command() {
    cli::Command c;
    c.name = "bios-image";
    c.summary = "a BIOS's chip image made again from the folder extract wrote, with changed parts (a Dell BIOS, or UEFI firmware with --original)";
    c.area = "Build";
    c.params = {
        cli::Positional{"folder", "the folder `extract` wrote"},
        cli::Positional{"output", "the image to write (default: FOLDER/bios-new.rom)", false},
        cli::Option{"--original", "", "UEFI firmware: the image the folder was extracted from", cli::Arg::Value, "BIOS.rom"},
    };
    c.handler = [](const cli::Args& a) -> int {
        const stdfs::path folder = fs::from_text(a.required("folder"));
        if (const std::optional<std::string> from = a.value("original")) {
            const stdfs::path original = fs::from_text(*from);
            const std::optional<std::string> to = a.value("output");
            const stdfs::path output = to ? fs::from_text(*to) : folder / "bios-new.rom";
            std::error_code ec;
            if (stdfs::equivalent(output, original, ec)) throw UsageError("build: that would write over the original");
            const Made made = make(folder, original);
            for (const std::string& line : made.changes) out("  {}\n", line);
            for (const std::string& line : made.warnings) out("  warning: {}\n", line);
            fs::write_file(output, made.rom);
            if (made.changes.empty()) out("  nothing is changed: the image is the original's, byte for byte\n");
            out("{} ({} bytes)\n", fs::to_text(output), made.rom.size());
            return kExitOk;
        }
        if (!is_folder(folder)) throw UsageError(std::format("build: '{}' has no bios.rom and blocks/; `extract` on a Dell BIOS update writes them (for UEFI firmware, name its image too: --original BIOS.rom)", fs::to_text(folder)));
        const std::optional<std::string> given = a.value("output");
        const stdfs::path output = given ? fs::from_text(*given) : folder / "bios-new.rom";
        std::error_code ec;
        if (stdfs::equivalent(output, folder / "bios.rom", ec)) throw UsageError("build: that would write over the original, bios.rom");
        const Made made = make(folder);
        for (const std::string& line : made.changes) out("  {}\n", line);
        fs::write_file(output, made.rom);
        if (made.rom == fs::read_file(folder / "bios.rom")) out("  nothing is changed: the image is the original's, byte for byte\n");
        out("{} ({} bytes, {} of them still free)\n", fs::to_text(output), made.rom.size(), made.room);
        return kExitOk;
    };
    return c;
}

}  // namespace cb::build::bios_image
