// cb-unity: alone (file-local names that other files in a batch also use)
// The Capstone API (core/capstone_api) answering x86 from CodeBreaker's own disassembler: the text each case gives is what Capstone
// 5.0.7 gives for the same bytes (checked side by side, work/system-rewrite/cs-compat), and the detail its callers read.
#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

#include "core/capstone_api.hpp"
#include "core/testing.hpp"

namespace cb {
namespace {

namespace cs = disasm::capstone;

std::string text(cs_mode mode, std::initializer_list<std::uint8_t> bytes, unsigned* id = nullptr) {
    const cs::Engine engine(CS_ARCH_X86, mode, {.detail = true});
    const std::vector<std::uint8_t> b(bytes);
    cs_insn* insn = nullptr;
    const std::size_t n = cs::api().cs_disasm(engine.handle(), b.data(), b.size(), 0x1000, 1, &insn);
    std::string out;
    if (n == 1) {
        out = std::string(insn->mnemonic) + (insn->op_str[0] ? " " : "") + insn->op_str;
        if (id != nullptr) *id = insn->id;
    }
    if (insn != nullptr) cs::api().cs_free(insn, n);
    return out;
}

CB_TEST("core.capstone_api.x86_text", [] {
    CB_CHECK_EQ(text(CS_MODE_32, {0x8B, 0x45, 0xFC}), std::string("mov eax, dword ptr [ebp - 4]"));
    CB_CHECK_EQ(text(CS_MODE_32, {0x8B, 0x85, 0xBC, 0xFE, 0xFF, 0xFF}), std::string("mov eax, dword ptr [ebp - 0x144]"));
    CB_CHECK_EQ(text(CS_MODE_32, {0x83, 0xE4, 0xF0}), std::string("and esp, 0xfffffff0"));
    CB_CHECK_EQ(text(CS_MODE_32, {0x6A, 0xFF}), std::string("push -1"));
    CB_CHECK_EQ(text(CS_MODE_32, {0x68, 0xFF, 0xFF, 0xFF, 0xFF}), std::string("push 0xffffffff"));
    CB_CHECK_EQ(text(CS_MODE_32, {0x74, 0x05}), std::string("je 0x1007"));
    CB_CHECK_EQ(text(CS_MODE_32, {0xF3, 0xA5}), std::string("rep movsd dword ptr es:[edi], dword ptr [esi]"));
    CB_CHECK_EQ(text(CS_MODE_32, {0xF3, 0xAB}), std::string("rep stosd dword ptr es:[edi], eax"));
    CB_CHECK_EQ(text(CS_MODE_32, {0xA6}), std::string("cmpsb byte ptr [esi], byte ptr es:[edi]"));
    CB_CHECK_EQ(text(CS_MODE_32, {0x64, 0xA1, 0x18, 0x00, 0x00, 0x00}), std::string("mov eax, dword ptr fs:[0x18]"));
    CB_CHECK_EQ(text(CS_MODE_32, {0xF0, 0x0F, 0xB1, 0x0A}), std::string("lock cmpxchg dword ptr [edx], ecx"));
    CB_CHECK_EQ(text(CS_MODE_32, {0xDD, 0x5D, 0xF8}), std::string("fstp qword ptr [ebp - 8]"));
    CB_CHECK_EQ(text(CS_MODE_32, {0xDB, 0x7C, 0x24, 0x04}), std::string("fstp xword ptr [esp + 4]"));
    CB_CHECK_EQ(text(CS_MODE_32, {0xD8, 0xF9}), std::string("fdivr st(1)"));
    CB_CHECK_EQ(text(CS_MODE_32, {0xDC, 0xCA}), std::string("fmul st(2), st(0)"));
    CB_CHECK_EQ(text(CS_MODE_32, {0xDF, 0xEF}), std::string("fucompi st(7)"));
    CB_CHECK_EQ(text(CS_MODE_32, {0x93}), std::string("xchg ebx, eax"));
    CB_CHECK_EQ(text(CS_MODE_32, {0x9A, 0x03, 0x00, 0x02, 0xF0, 0x9A, 0x03}), std::string("lcall 0x39a, 0xf0020003"));
    CB_CHECK_EQ(text(CS_MODE_32, {0xEA, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00}), std::string("ljmp 0x10:0"));
    CB_CHECK_EQ(text(CS_MODE_32, {0xC0, 0x33, 0x40}), std::string("sal byte ptr [ebx], 0x40"));
    CB_CHECK_EQ(text(CS_MODE_32, {0x69, 0x00, 0x00, 0x00, 0x00, 0xBA}), std::string("imul eax, dword ptr [eax], 0xba000000"));
    CB_CHECK_EQ(text(CS_MODE_32, {0x61}), std::string("popal"));
    CB_CHECK_EQ(text(CS_MODE_16, {0xC4, 0xB6, 0x48, 0xFC}), std::string("les si, ptr [bp - 0x3b8]"));
    CB_CHECK_EQ(text(CS_MODE_16, {0x9A, 0x58, 0x00, 0x00, 0x00}), std::string("lcall 0, 0x58"));
    CB_CHECK_EQ(text(CS_MODE_16, {0x68, 0x00, 0x80}), std::string("push 0x8000"));
    CB_CHECK_EQ(text(CS_MODE_64, {0x48, 0xFF, 0x15, 0x8F, 0xCC, 0x08, 0x00}), std::string("call qword ptr [rip + 0x8cc8f]"));
    CB_CHECK_EQ(text(CS_MODE_64, {0x65, 0x48, 0x8B, 0x04, 0x25, 0x60, 0x00, 0x00, 0x00}), std::string("mov rax, qword ptr gs:[0x60]"));
    CB_CHECK_EQ(text(CS_MODE_64, {0x48, 0xB8, 0x00, 0x00, 0x00, 0x22, 0x22, 0x00, 0x00, 0x00}), std::string("movabs rax, 0x2222000000"));
    CB_CHECK_EQ(text(CS_MODE_64, {0x48, 0x81, 0xE1, 0x00, 0xF0, 0xFF, 0xFF}), std::string("and rcx, 0xfffffffffffff000"));
    CB_CHECK_EQ(text(CS_MODE_64, {0x62, 0xF2, 0x3D, 0x50, 0xB8, 0x41, 0x01}), std::string("vfmadd231ps zmm0, zmm24, dword ptr [rcx + 4]{1to16}"));
    unsigned id = 0;
    CB_CHECK_EQ(text(CS_MODE_32, {0x0F, 0x95, 0xC0}, &id), std::string("setne al"));
    CB_CHECK_EQ(id, static_cast<unsigned>(X86_INS_SETNE));
    // Capstone's own mistakes, read right: 16-bit 99 is cwd (Capstone: cdq)
    CB_CHECK_EQ(text(CS_MODE_16, {0x99}), std::string("cwd"));
});

CB_TEST("core.capstone_api.x86_detail", [] {
    const auto& api = cs::api();
    const cs::Engine engine(CS_ARCH_X86, CS_MODE_32, {.detail = true});
    const std::vector<std::uint8_t> b = {0xC7, 0x45, 0xF8, 0x14, 0x01, 0x00, 0x00};   // mov dword ptr [ebp - 8], 0x114
    cs_insn* insn = nullptr;
    CB_CHECK_EQ(api.cs_disasm(engine.handle(), b.data(), b.size(), 0x1000, 1, &insn), 1u);
    const cs_x86& x = insn->detail->x86;
    CB_CHECK_EQ(static_cast<unsigned>(x.op_count), 2u);
    CB_CHECK_EQ(static_cast<int>(x.operands[0].type), static_cast<int>(X86_OP_MEM));
    CB_CHECK_EQ(static_cast<int>(x.operands[0].mem.base), static_cast<int>(X86_REG_EBP));
    CB_CHECK_EQ(x.operands[0].mem.disp, -8);
    CB_CHECK_EQ(static_cast<unsigned>(x.operands[0].size), 4u);
    CB_CHECK_EQ(static_cast<int>(x.operands[1].type), static_cast<int>(X86_OP_IMM));
    CB_CHECK_EQ(x.operands[1].imm, 0x114);
    CB_CHECK_EQ(static_cast<unsigned>(x.encoding.disp_offset), 2u);
    CB_CHECK_EQ(static_cast<unsigned>(x.encoding.imm_offset), 3u);
    CB_CHECK_EQ(static_cast<unsigned>(x.modrm), 0x45u);
    api.cs_free(insn, 1);

    const std::vector<std::uint8_t> call = {0xE8, 0x00, 0x00, 0x00, 0x00};
    CB_CHECK_EQ(api.cs_disasm(engine.handle(), call.data(), call.size(), 0x1000, 1, &insn), 1u);
    CB_CHECK(api.cs_insn_group(engine.handle(), insn, CS_GRP_CALL));
    CB_CHECK(api.cs_insn_group(engine.handle(), insn, CS_GRP_BRANCH_RELATIVE));
    cs_regs read{}, written{};
    std::uint8_t nr = 0, nw = 0;
    CB_CHECK_EQ(static_cast<int>(api.cs_regs_access(engine.handle(), insn, read, &nr, written, &nw)), static_cast<int>(CS_ERR_OK));
    bool writes_esp = false;
    for (unsigned i = 0; i < nw; ++i) writes_esp = writes_esp || written[i] == X86_REG_ESP;
    CB_CHECK(writes_esp);
    api.cs_free(insn, 1);

    // the iterator over a slot of its own
    const cs::Engine iter(CS_ARCH_X86, CS_MODE_32, {.detail = true, .slot = true});
    const std::vector<std::uint8_t> two = {0x55, 0x8B, 0xEC};
    const std::uint8_t* code = two.data();
    std::size_t size = two.size();
    std::uint64_t address = 0x1000;
    CB_CHECK(api.cs_disasm_iter(iter.handle(), &code, &size, &address, iter.slot()));
    CB_CHECK_EQ(std::string(iter.slot()->mnemonic), std::string("push"));
    CB_CHECK(api.cs_disasm_iter(iter.handle(), &code, &size, &address, iter.slot()));
    CB_CHECK_EQ(std::string(iter.slot()->op_str), std::string("ebp, esp"));
    CB_CHECK(!api.cs_disasm_iter(iter.handle(), &code, &size, &address, iter.slot()));
});

// The registers an instruction reads and writes (cs_regs_access) as sorted names, "reads / writes": what Capstone 5.0.7 answers.
std::string accessed(cs_mode mode, const std::vector<std::uint8_t>& bytes) {
    const auto& api = cs::api();
    const cs::Engine engine(CS_ARCH_X86, mode, {.detail = true});
    cs_insn* insn = nullptr;
    if (api.cs_disasm(engine.handle(), bytes.data(), bytes.size(), 0x1000, 1, &insn) != 1) return "(none)";
    cs_regs read{}, written{};
    std::uint8_t nr = 0, nw = 0;
    api.cs_regs_access(engine.handle(), insn, read, &nr, written, &nw);
    const auto names = [&](const std::uint16_t* regs, std::uint8_t n) {
        std::vector<std::string> v;
        for (std::uint8_t i = 0; i < n; ++i) v.emplace_back(api.cs_reg_name(engine.handle(), regs[i]));
        std::sort(v.begin(), v.end());
        v.erase(std::unique(v.begin(), v.end()), v.end());
        std::string out;
        for (const std::string& r : v) out += (out.empty() ? "" : ",") + r;
        return out;
    };
    const std::string out = names(read, nr) + " / " + names(written, nw);
    api.cs_free(insn, 1);
    return out;
}

CB_TEST("core.capstone_api.x86_registers", [] {
    // Capstone's tables, mode quirks included: a 16-bit push names esp; push ds names nothing; rep reads and writes the count
    CB_CHECK_EQ(accessed(CS_MODE_16, {0x55}), std::string("bp,esp / esp"));
    CB_CHECK_EQ(accessed(CS_MODE_16, {0x1E}), std::string(" / "));
    CB_CHECK_EQ(accessed(CS_MODE_16, {0xF3, 0xA5}), std::string("cx,di,es,flags,si / cx,di,si"));
    CB_CHECK_EQ(accessed(CS_MODE_16, {0xC3}), std::string("sp / sp"));
    CB_CHECK_EQ(accessed(CS_MODE_32, {0xD9, 0xC9}), std::string("st(0) / fpsw"));   // fxch st(1): st(0) first, as Capstone's printer adds it
    CB_CHECK_EQ(accessed(CS_MODE_32, {0xEF}), std::string("dx,eax / "));
    CB_CHECK_EQ(accessed(CS_MODE_32, {0xD3, 0xE0}), std::string("cl,eax / eax,eflags"));
    CB_CHECK_EQ(accessed(CS_MODE_32, {0xE8, 0x00, 0x00, 0x00, 0x00}), std::string("eip,esp / esp"));
    CB_CHECK_EQ(accessed(CS_MODE_64, {0xF3, 0x48, 0xAB}), std::string("rax,rcx,rdi,rflags / rcx,rdi"));
});

}  // namespace
}  // namespace cb
