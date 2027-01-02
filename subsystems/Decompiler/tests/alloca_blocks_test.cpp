// Tests of decompile/alloca_blocks.hpp: calls of the stack probe, written over the code of one of lz32.dll's functions.
#include "decompile/alloca_blocks.hpp"

#include <algorithm>
#include <format>
#include <string>
#include <vector>

#include "core/fs.hpp"
#include "core/testing.hpp"
#include "formats/pe.hpp"

namespace allocas = cb::decompile::allocas;
namespace pe = cb::formats::pe;
using cb::Bytes;
using std::string;

namespace {

struct Made {
    allocas::Shown shown;
    allocas::Va at = 0;
    Bytes file;   // allocas.bin
};

// `before`, a call of the probe (which is 60h behind the function's start) and `after`, from the start of a function
Made made_of(const Bytes& before, const Bytes& after, const std::filesystem::path& folder) {
    Bytes file = cb::fs::read_file(cb::testing::data_path("formats/testdata/lz32.dll"));
    const pe::Image image = pe::Image::parse(file);
    const std::uint32_t rva = image.exports().front().rva;
    Bytes code = before;
    cb::append(code, Bytes{0xE8, static_cast<std::uint8_t>(0x60 - before.size() - 5), 0, 0, 0});
    cb::append(code, after);
    std::ranges::copy(code, file.begin() + static_cast<std::ptrdiff_t>(image.file_offset(rva).value()));
    const auto at = static_cast<allocas::Va>(image.header().image_base + rva);
    Made made{allocas::show(pe::Image::parse(file), {at + 0x60}, folder), at, {}};
    if (!made.shown.places.empty()) made.file = cb::fs::read_file(folder / "allocas.bin");
    return made;
}

const Bytes kSize{0x8D, 0x44, 0x45, 0x05, 0x24, 0xFC};   // lea eax, [ebp + eax*2 + 5] / and al, 0FCh
bool has(const Bytes& all, const Bytes& part) { return !std::ranges::search(all, part).empty(); }

}  // namespace

CB_TEST("decompile.alloca_blocks.a_block_is_what_a_call_gives", [] {
    cb::fs::ScopedTempDir dir("allocas");
    const Made m = made_of(kSize, {0x8B, 0xF4, 0x57}, dir.path());   // ... / call the probe / mov esi, esp / push edi
    CB_CHECK(m.shown.places == std::vector<allocas::Va>{m.at + 6});
    CB_CHECK_EQ(m.shown.lines.size(), std::size_t{4});               // the jump, the `mov`, the memory and _alloca
    CB_CHECK(m.shown.lines[0].starts_with(std::format("bytes\t{:x}\t", m.at + 6)) && m.shown.lines[1].starts_with(std::format("bytes\t{:x}\t", m.at + 11)));
    CB_CHECK(m.shown.lines[3].starts_with("F\t") && m.shown.lines[3].ends_with("\t_alloca\t4"));
    CB_CHECK_EQ(m.file[0], 0xE9);
    CB_CHECK(m.file[5] == 0x8B && m.file[6] == 0xF0);                // mov esi, eax
    CB_CHECK(has(m.file, {0xC2, 0x04, 0x00, 0x90, 0x50, 0xE8, 0xF6, 0xFF, 0xFF, 0xFF, 0xE9}));   // _alloca's code; push eax / call it / jmp back
});

CB_TEST("decompile.alloca_blocks.the_place_is_taken_in_every_form", [] {
    cb::fs::ScopedTempDir dir("allocas");
    CB_CHECK(has(made_of(kSize, {0x89, 0x65, 0xF0}, dir.path()).file, {0x89, 0x45, 0xF0}));              // mov [ebp - 10h], esp
    CB_CHECK(has(made_of(kSize, {0x89, 0xA5, 0, 0xFF, 0xFF, 0xFF}, dir.path()).file, {0x89, 0x85, 0, 0xFF, 0xFF, 0xFF}));
    CB_CHECK(has(made_of(kSize, {0x8B, 0x8E, 0x10, 2, 0, 0, 0x89, 0x65, 0xF0}, dir.path()).file, {0x89, 0x45, 0xF0}));   // mov ecx, [esi + 210h] in between
    // a function with a `__try` keeps ESP at [ebp - 18h] as well: that is not the block
    const Made both = made_of(kSize, {0x89, 0x65, 0xE8, 0x89, 0x65, 0xE0}, dir.path());
    CB_CHECK(has(both.file, {0x89, 0x45, 0xE0}) && !has(both.file, {0x89, 0x45, 0xE8}));
    CB_CHECK(has(made_of(kSize, {0x89, 0x65, 0xE8, 0x57}, dir.path()).file, {0x89, 0x45, 0xE8}));        // alone it is
});

CB_TEST("decompile.alloca_blocks.a_frame_is_none", [] {
    cb::fs::ScopedTempDir dir("allocas");
    CB_CHECK(made_of({0x90, 0xB8, 0, 0x20, 0, 0}, {0x8B, 0xF4}, dir.path()).shown.places.empty());        // mov eax, 2000h: a large frame
    CB_CHECK(made_of(kSize, {0x53, 0x56, 0x89, 0x65, 0xE8}, dir.path()).shown.places.empty());            // push ebx / push esi / ...: the same, its size from elsewhere
    CB_CHECK(made_of(kSize, {0x8B, 0xC8, 0x8B, 0xF4}, dir.path()).shown.places.empty());                  // mov ecx, eax: what the probe left in EAX is used
});
