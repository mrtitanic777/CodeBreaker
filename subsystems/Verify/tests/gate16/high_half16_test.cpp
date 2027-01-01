// Whether a run left a result in DX (gate16/high_half16).
#include "verify/gate16/high_half16.hpp"

#include "core/testing.hpp"

using namespace cb;
using namespace cb::verify::gate16;
namespace dsc = cb::decompile::describe;

namespace {

// The code run from its first byte to its last; a near call to 100h gives four bytes, one to 200h two.
bool gives(const Bytes& code) {
    const std::vector<dsc::Insn> body = dsc::function_code(ByteView(code), 0, static_cast<std::int64_t>(code.size()), true);
    std::vector<std::uint64_t> way;
    for (const dsc::Insn& i : body) way.push_back(static_cast<std::uint64_t>(i.address));
    return gives_high_half(body, way, [](const dsc::Insn& i) { return i.imm_first() && (i.first_imm() & 0xFFFF) == 0x100; });
}

}  // namespace

CB_TEST("verify.high_half16.the_last_write_of_dx_tells_whether_it_is_a_result", [] {
    CB_CHECK(gives({0xB8, 1, 0, 0xBA, 2, 0, 0xC3}));                      // mov ax, 1 / mov dx, 2 / ret
    CB_CHECK(gives({0xBA, 2, 0, 0xB8, 1, 0, 0x1F, 0x5E, 0xC9, 0xCB}));    // mov dx, 2 / mov ax, 1 / pop ds / pop si / leave / retf
    CB_CHECK(gives({0xB8, 1, 0, 0x33, 0xD2, 0xC3}));                      // mov ax, 1 / xor dx, dx
    CB_CHECK(gives({0xB8, 1, 0, 0x99, 0xC3}));                            // mov ax, 1 / cwd
    CB_CHECK(gives({0xF7, 0xE1, 0xC3}));                                  // mul cx
    CB_CHECK(!gives({0xF7, 0xF1, 0xC3}));                                 // div cx
    CB_CHECK(!gives({0xF7, 0xE1, 0x8B, 0xC6, 0xC3}));                     // mul cx / mov ax, si
    CB_CHECK(!gives({0x8B, 0x56, 4, 0x89, 0x16, 0x10, 0, 0xB8, 1, 0, 0xC3}));   // mov dx, [bp+4] / mov [10h], dx / mov ax, 1
    CB_CHECK(!gives({0x0B, 0xD0, 0x74, 0, 0xB8, 1, 0, 0xC3}));            // or dx, ax / jz the next / mov ax, 1
    CB_CHECK(!gives({0xB2, 1, 0xB8, 1, 0, 0xC3}));                        // mov dl, 1
    CB_CHECK(!gives({0xB8, 1, 0, 0xC3}));                                 // nothing: what it was entered with
});

CB_TEST("verify.high_half16.a_callee_gives_what_it_is_declared_with", [] {
    CB_CHECK(gives({0xE8, 0xFD, 0, 0xC3}));                     // call 100h
    CB_CHECK(!gives({0xE8, 0xFD, 1, 0xC3}));                    // call 200h
    CB_CHECK(!gives({0xE8, 0xFD, 0, 0x33, 0xC0, 0xC3}));        // call 100h / xor ax, ax
    CB_CHECK(!gives({0xFF, 0x1E, 0x10, 0, 0xC3}));              // call far [10h]: nobody knows
    CB_CHECK(gives({0xE8, 0xFD, 1, 0x8B, 0x56, 0xFE, 0xC3}));   // call 200h / mov dx, [bp-2]
});
