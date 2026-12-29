// own_assembler_test.cpp -- 16-bit assembly in MASM's words by our own assembler: the bytes, the fixups and what the linker is told.
#include "toolchain/asm/own_assembler.hpp"

#include <algorithm>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "core/testing.hpp"
#include "core/testing_work.hpp"
#include "toolchain/asm/assembly.hpp"

namespace as = cb::build::assembly;

namespace {

constexpr std::string_view kHead = ".386p\nCODE1 segment byte public use16 'MCODE'\n        assume cs:CODE1, ds:nothing, es:nothing, ss:nothing\n";
constexpr std::string_view kTail = "CODE1 ends\nend\n";

cb::Bytes bytes_of(std::string_view lines) {
    const as::Assembled made = as::assemble_own(std::string(kHead) + std::string(lines) + std::string(kTail), "piece.asm");
    CB_CHECK_EQ(made.log, "");
    if (!made.object) return {};
    const auto data = as::last_segment_data(*made.object);
    return data.empty() ? cb::Bytes{} : data.begin()->second;
}

// The body of each record of a kind.
std::vector<cb::Bytes> records(const cb::Bytes& object, std::uint8_t kind) {
    std::vector<cb::Bytes> out;
    for (std::size_t at = 0; at + 3 < object.size();) {
        const std::size_t size = object[at + 1] | static_cast<std::size_t>(object[at + 2]) << 8;
        if (object[at] == kind) out.emplace_back(object.begin() + static_cast<std::ptrdiff_t>(at + 3), object.begin() + static_cast<std::ptrdiff_t>(at + 2 + size));
        at += 3 + size;
    }
    return out;
}

}  // namespace

CB_TEST("own_assembler.of_two_encodings_the_one_that_MASM_takes", [] {
    CB_CHECK(bytes_of("mov ax, bx\n") == (cb::Bytes{0x8B, 0xC3}));
    CB_CHECK(bytes_of("xchg si, di\n") == (cb::Bytes{0x87, 0xFE}));
    CB_CHECK(bytes_of("cmp ax, 2\n") == (cb::Bytes{0x83, 0xF8, 0x02}));
    CB_CHECK(bytes_of("push dword ptr es:[bx + 6]\n") == (cb::Bytes{0x66, 0x26, 0xFF, 0x77, 0x06}));
    CB_CHECK(bytes_of("rep movsd\n") == (cb::Bytes{0xF3, 0x66, 0xA5}));
    CB_CHECK(bytes_of("push 030000h\n") == (cb::Bytes{0x66, 0x68, 0x00, 0x00, 0x03, 0x00}));
    CB_CHECK(bytes_of("int 003h\n") == (cb::Bytes{0xCC}));
    CB_CHECK(bytes_of("mov ax, word ptr ds:[010h]\n") == (cb::Bytes{0xA1, 0x10, 0x00}));
    CB_CHECK(bytes_of("fstp st(1)\n") == (cb::Bytes{0xDD, 0xD9}));
    CB_CHECK(bytes_of("db 3 dup (0CCh)\n") == (cb::Bytes{0xCC, 0xCC, 0xCC}));
});

CB_TEST("own_assembler.a_far_address_is_one_fixup_and_data_among_instructions_is_told", [] {
    const as::Assembled made = as::assemble_own(std::string(kHead) + "        extrn _F:far\n        public _me\n_me:\n        call far ptr _F\n        dw 1234h\n        ret\n" + std::string(kTail), "piece.asm");
    CB_CHECK(made.object.has_value());
    if (!(made.object.has_value())) return;
    const auto fixups = records(*made.object, 0x9C);
    CB_CHECK(fixups.size() == 1);
    if (!(fixups.size() == 1)) return;
    CB_CHECK(fixups[0] == (cb::Bytes{0xCC, 0x01, 0x56, 0x01}));   // (a far address, at 1, of the first outside name)
    const auto comments = records(*made.object, 0x88);
    CB_CHECK(std::find(comments.begin(), comments.end(), cb::Bytes{0x80, 0xFE, 'O', 1}) != comments.end());
    CB_CHECK(std::find(comments.begin(), comments.end(), cb::Bytes{0x80, 0xFD, 's', 1, 5, 0, 7, 0}) != comments.end());
});

CB_TEST("own_assembler.a_number_for_everyone_a_label_inside_an_instruction_mistakes_by_their_lines", [] {
    const as::Assembled number = as::assemble_own("public AHINCR\nAHINCR equ 08h\nend\n", "constants.asm");
    CB_CHECK(number.object.has_value());
    if (!(number.object.has_value())) return;
    CB_CHECK(records(*number.object, 0x90) == (std::vector<cb::Bytes>{{0, 0, 0, 0, 6, 'A', 'H', 'I', 'N', 'C', 'R', 8, 0, 0}}));
    CB_CHECK(bytes_of("nop\norg $-1\nL_1:\norg $+1\ndw L_1\n") == (cb::Bytes{0x90, 0x00, 0x00}));
    const as::Assembled wrong = as::assemble_own(std::string(kHead) + "nop\nmov ax, bl\n" + std::string(kTail), "piece.asm");
    CB_CHECK(!wrong.object);
    CB_CHECK(wrong.log.starts_with("piece.asm(5): Error! "));
    CB_CHECK(as::assemble_own("S struc\n", "piece.asm").log.starts_with("piece.asm(1): Error! "));
});

CB_TEST("own_assembler.which_instructions_come_back_as_they_were_without_a_program", [] {
    const std::filesystem::path folder = cb::testing::work_path("own-assembler-test");
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    as::Prober prober(as::Tools{}, folder / "known.json");
    const std::vector<as::Candidate> asked = {{"mov ax, bx", {0x8B, 0xC3}, {0, 0}}, {"mov ax, bx", {0x89, 0xD8}, {0, 0}}, {"no such thing", {0x90}, {0}}, {"mov ax, 5", {0xB8, 0x05}, {0, 0, 1}}};
    const std::set<as::Candidate> good = prober.probe(asked, {}, {}, folder, as::Mode::Own16);
    CB_CHECK_EQ(good.size(), 2u);
    CB_CHECK(good.contains(asked[0]));
    CB_CHECK(good.contains(asked[3]));   // (its last byte is the loader's)
    std::filesystem::remove_all(folder);
});
