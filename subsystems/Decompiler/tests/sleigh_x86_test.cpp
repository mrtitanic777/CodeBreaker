// cb-unity: alone (file-local names that other files in a batch also use)
// The x86 descriptions read as the processor does (L13 in docs/design/decompiler-fork.md: each case below was a difference from
// Capstone 5.0.7 on real code, confirmed on the bytes given), and the reader's detail: operands, registers read and written, and where
// an instruction's immediate and displacement sit in its bytes (each checked against what Capstone reports for the same bytes).
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

#include "base/config.hpp"
#include "core/env.hpp"
#include "core/testing.hpp"
#include "decompile/engine/sleigh_reader.hh"

namespace cb {
namespace {

namespace sl = decompile::sleigh;

std::filesystem::path languages_dir() {
    if (const auto env = env::path("CB_LANGUAGES_DIR")) return *env;
    return config::current().checkout_root() / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
}

const sl::Reader& reader(int bits) {
    static const sl::Reader x16(languages_dir() / "x86.sla", {{"addrsize", 0}, {"opsize", 0}});
    static const sl::Reader x32(languages_dir() / "x86.sla", {{"addrsize", 1}, {"opsize", 1}});
    static const sl::Reader x64(languages_dir() / "x86-64.sla", {{"longMode", 1}, {"bit64", 1}, {"addrsize", 2}, {"opsize", 1}});
    return bits == 16 ? x16 : bits == 32 ? x32 : x64;
}

constexpr std::uint64_t kBase = 0x1000;

// The instruction the bytes are, as text ("" when they are none).
std::string text(int bits, std::initializer_list<std::uint8_t> bytes, std::size_t* length = nullptr) {
    const std::vector<std::uint8_t> b(bytes);
    const sl::Instruction i = reader(bits).at(b.data(), b.size(), kBase, kBase);
    if (length != nullptr) *length = i.length;
    if (i.length == 0) return "";
    return i.operands.empty() ? i.mnemonic : i.mnemonic + " " + i.operands;
}

sl::Detail detail(int bits, std::initializer_list<std::uint8_t> bytes) {
    const std::vector<std::uint8_t> b(bytes);
    return reader(bits).detail(b.data(), b.size(), kBase, kBase);
}

bool has(const std::vector<sl::RegisterUse>& list, const std::string& name) {
    for (const sl::RegisterUse& u : list) if (u.name == name) return true;
    return false;
}

CB_TEST("decompile.sleigh_x86.prefixes", [] {
    std::size_t n = 0;
    CB_CHECK_EQ(text(32, {0x66, 0x66, 0x69, 0xC0, 0x12, 0x34}, &n), std::string("IMUL AX,AX,0x3412"));   // two 66s are one
    CB_CHECK_EQ(n, 6u);
    CB_CHECK_EQ(text(64, {0x40, 0x41, 0x42, 0xB0, 0x43}), std::string("MOV AL,0x43"));   // only the last REX counts
    CB_CHECK_EQ(text(64, {0x44, 0xF0, 0x00, 0x00}), std::string("ADD.LOCK byte ptr [RAX],AL"));   // a REX before LOCK is ignored
    CB_CHECK_EQ(text(64, {0x2E, 0x46, 0x09, 0x00}), std::string("OR dword ptr CS:[RAX],R8D"));
});

CB_TEST("decompile.sleigh_x86.names", [] {
    CB_CHECK_EQ(text(16, {0x8E, 0xC0}), std::string("MOV ES,AX"));
    CB_CHECK_EQ(text(32, {0x0F, 0x18, 0x08}), std::string("PREFETCHT0 byte ptr [EAX]"));
    CB_CHECK_EQ(text(32, {0x0F, 0x18, 0x00}), std::string("PREFETCHNTA byte ptr [EAX]"));
    CB_CHECK_EQ(text(64, {0x48, 0xA7}), std::string("CMPSQ RDI,RSI"));
    CB_CHECK_EQ(text(64, {0xF3, 0x0F, 0x09}), std::string("WBNOINVD"));
    CB_CHECK_EQ(text(32, {0xD9, 0xD8}), std::string("FSTP ST0"));
    CB_CHECK_EQ(text(32, {0x0F, 0x05}), std::string("SYSCALL"));
    CB_CHECK_EQ(text(64, {0x62, 0xF1, 0x74, 0xD9, 0x58, 0x00}), std::string("VADDPS ZMM0{K1}{z}, ZMM1, dword ptr [RAX]{1to16}"));
    CB_CHECK_EQ(text(32, {0xF2, 0xFF, 0xD0}), std::string("CALL.BND EAX"));
    CB_CHECK_EQ(text(64, {0x3E, 0xFF, 0xD0}), std::string("CALL.NOTRACK RAX"));
    CB_CHECK_EQ(text(64, {0x63, 0x40, 0x03}), std::string("MOVSXD EAX,dword ptr [RAX + 0x3]"));
    CB_CHECK_EQ(text(64, {0x67, 0x63, 0x40, 0x03}), std::string("MOVSXD EAX,dword ptr [EAX + 0x3]"));
    CB_CHECK_EQ(text(64, {0x0F, 0x79, 0xC1}), std::string("VMWRITE RAX, RCX"));
    CB_CHECK_EQ(text(64, {0x62, 0x52, 0x7D, 0x48, 0x7C, 0xD1}), std::string("VPBROADCASTD ZMM10, R9D"));
    CB_CHECK_EQ(text(64, {0x62, 0xD2, 0xFD, 0x48, 0x7C, 0xC1}), std::string("VPBROADCASTQ ZMM0, R9"));
});

// L14: operands, vector lengths and prefixes, each read as Zydis 5.0 reads the same bytes.
CB_TEST("decompile.sleigh_x86.operands", [] {
    CB_CHECK_EQ(text(64, {0xF2, 0x0F, 0xD6, 0xC1}), std::string("MOVDQ2Q MM0, XMM1"));
    CB_CHECK_EQ(text(64, {0x66, 0x0F, 0x38, 0x82, 0x11}), std::string("INVPCID RDX, xmmword ptr [RCX]"));
    CB_CHECK_EQ(text(64, {0x62, 0xF1, 0x7C, 0x18, 0x58, 0xC1}), std::string("VADDPS ZMM0, ZMM0, ZMM1"));
    CB_CHECK_EQ(text(64, {0x62, 0xF1, 0xFD, 0x38, 0x5A, 0xC1}), std::string("VCVTPD2PS YMM0, ZMM1"));
    CB_CHECK_EQ(text(64, {0x62, 0xF1, 0xFF, 0x28, 0xE6, 0xC1}), std::string("VCVTPD2DQ XMM0, YMM1"));
    CB_CHECK_EQ(text(64, {0x62, 0xF1, 0x7C, 0x48, 0x11, 0xC1}), std::string("VMOVUPS ZMM1, ZMM0"));
    CB_CHECK_EQ(text(64, {0xC4, 0xE3, 0x79, 0x15, 0xC1, 0x11}), std::string("VPEXTRW ECX, XMM0, 0x11"));
    CB_CHECK_EQ(text(64, {0x66, 0x0F, 0x3A, 0x17, 0x11, 0x22}), std::string("EXTRACTPS dword ptr [RCX], XMM2, 0x22"));
    CB_CHECK_EQ(text(64, {0x0F, 0x02, 0x11}), std::string("LAR EDX,word ptr [RCX]"));
    CB_CHECK_EQ(text(64, {0x66, 0xFF, 0xD0}), std::string("CALL RAX"));
    CB_CHECK_EQ(text(64, {0x67, 0x43, 0xB6, 0xA5}), std::string("MOV R14B,0xa5"));
    CB_CHECK_EQ(text(64, {0xF3, 0x0F, 0x1E, 0xC8}), std::string("RDSSPD EAX"));
    CB_CHECK_EQ(text(64, {0xF3, 0x48, 0x0F, 0x1E, 0xCA}), std::string("RDSSPQ RDX"));
    CB_CHECK_EQ(text(32, {0xF3, 0x0F, 0x1E, 0xC8}), std::string("RDSSPD EAX"));
    CB_CHECK_EQ(text(32, {0xDC, 0xD1}), std::string("FCOM ST1"));
    std::size_t n = 0;
    CB_CHECK_EQ(text(64, {0x49, 0x4A, 0x4B, 0x4C, 0x4D, 0x4E, 0x4E, 0x4E, 0x4F, 0x4E, 0x4E, 0x4E, 0x4E, 0x4E, 0x50}, &n), std::string("PUSH RAX"));   // 15 bytes: the longest there is
    CB_CHECK_EQ(n, 15u);
});

// L15: the instruction sets the description did not have.
CB_TEST("decompile.sleigh_x86.newer_sets", [] {
    CB_CHECK_EQ(text(64, {0x8F, 0xE9, 0x70, 0x01, 0xC9}), std::string("BLCFILL ECX, ECX"));
    CB_CHECK_EQ(text(64, {0x8F, 0xEA, 0x78, 0x10, 0xC1, 0x11, 0x22, 0x33, 0x44}), std::string("BEXTR EAX, ECX, 0x44332211"));
    CB_CHECK_EQ(text(64, {0x8F, 0xE8, 0x70, 0x85, 0xC2, 0x30}), std::string("VPMACSSWW XMM0, XMM1, XMM2, XMM3"));
    CB_CHECK_EQ(text(64, {0x8F, 0xE9, 0x78, 0x93, 0xC1}), std::string("VPROTQ XMM0, XMM1, XMM0"));
    CB_CHECK_EQ(text(64, {0xC4, 0xE3, 0xF9, 0x6A, 0xC2, 0x30}), std::string("VFMADDSS XMM0, XMM0, XMM3, XMM2"));
    CB_CHECK_EQ(text(64, {0xC4, 0xE3, 0x79, 0x69, 0xC2, 0x30}), std::string("VFMADDPD XMM0, XMM0, XMM2, XMM3"));
    CB_CHECK_EQ(text(64, {0xC4, 0xE2, 0x63, 0x5E, 0xCA}), std::string("TDPBSSD TMM1, TMM2, TMM3"));
    CB_CHECK_EQ(text(64, {0xC4, 0xE2, 0x73, 0x50, 0xC2}), std::string("VPDPBSSD XMM0, XMM1, XMM2"));
    CB_CHECK_EQ(text(64, {0xC4, 0xE2, 0x72, 0xD2, 0xC2}), std::string("VPDPWSUD XMM0, XMM1, XMM2"));
    CB_CHECK_EQ(text(64, {0xC4, 0xE2, 0x7F, 0xCB, 0xC1}), std::string("VSHA512RNDS2 YMM0, YMM0, XMM1"));
    CB_CHECK_EQ(text(64, {0xC4, 0xE3, 0x71, 0xDE, 0xC2, 0x05}), std::string("VSM3RNDS2 XMM0, XMM1, XMM2, 0x5"));
    CB_CHECK_EQ(text(64, {0xC4, 0xE2, 0xF1, 0xB4, 0xC2}), std::string("VPMADD52LUQ XMM0, XMM1, XMM2"));
    CB_CHECK_EQ(text(64, {0xF3, 0x0F, 0x38, 0xDC, 0x00}), std::string("AESENC128KL XMM0, [RAX]"));
    CB_CHECK_EQ(text(64, {0x66, 0x0F, 0x01, 0xCC}), std::string("TDCALL"));
    CB_CHECK_EQ(text(64, {0x62, 0xF2, 0x7F, 0x48, 0x9A, 0x48, 0x01}), std::string("V4FMADDPS ZMM1, ZMM0, xmmword ptr [RAX + 0x10]"));
    CB_CHECK_EQ(text(64, {0x8F, 0x00}), std::string("POP qword ptr [RAX]"));
    CB_CHECK_EQ(text(32, {0x8F, 0xE9, 0x70, 0x01, 0xC9}), std::string("BLCFILL ECX, ECX"));
    CB_CHECK_EQ(text(32, {0x0F, 0x01, 0xCF}), std::string("ENCLS"));
    CB_CHECK_EQ(text(32, {0x8F, 0x00}), std::string("POP dword ptr [EAX]"));
});

CB_TEST("decompile.sleigh_x86.invalid", [] {
    CB_CHECK_EQ(text(64, {0x62, 0xF1, 0x7C, 0x68, 0x58, 0xC1}), std::string());   // EVEX: no vector length 3
    CB_CHECK_EQ(text(64, {0x49, 0x4A, 0x4B, 0x4C, 0x4D, 0x4E, 0x4E, 0x4E, 0x4F, 0x4E, 0x4E, 0x4E, 0x4E, 0x4E, 0x4E, 0x50}), std::string());   // 16 bytes
    CB_CHECK_EQ(text(32, {0xFF, 0x3A}), std::string());        // FF /7
    CB_CHECK_EQ(text(32, {0xFE, 0x10}), std::string());        // FE /2
    CB_CHECK_EQ(text(64, {0xEA, 1, 2, 3, 4, 5, 6}), std::string());   // no far jump to an immediate in 64-bit code
    CB_CHECK_EQ(text(64, {0x9A, 1, 2, 3, 4, 5, 6}), std::string());
    CB_CHECK_EQ(text(64, {0x67, 0x2F}), std::string());        // DAS (a 67 used to let it through)
    CB_CHECK_EQ(text(64, {0xCE}), std::string());              // INTO
    CB_CHECK_EQ(text(32, {0x2F}), std::string("DAS"));
});

// L16: what L14's EVEX and mask forms still read wrongly, each case as Zydis 5.0 reads it.
CB_TEST("decompile.sleigh_x86.evex_fields", [] {
    CB_CHECK_EQ(text(64, {0xC5, 0xED, 0x41, 0xCB}), std::string("KANDB K1, K2, K3"));   // a second source other than K0
    CB_CHECK_EQ(text(32, {0xC5, 0xED, 0x41, 0xCB}), std::string("KANDB K1, K2, K3"));
    CB_CHECK_EQ(text(64, {0x62, 0xF1, 0x7C, 0x38, 0x58, 0xC1}), std::string("VADDPS ZMM0, ZMM0, ZMM1"));
    CB_CHECK_EQ(text(64, {0x62, 0xF1, 0x7C, 0x88, 0x58, 0xC1}), std::string());   // zeroing without a mask
    CB_CHECK_EQ(text(64, {0x62, 0xF1, 0x7C, 0xC9, 0x11, 0x00}), std::string());   // zeroing in memory
    CB_CHECK_EQ(text(64, {0x62, 0xF5, 0x7C, 0x08, 0x58, 0x40, 0x01}), std::string("VADDPH XMM0, XMM0, xmmword ptr [RAX + 0x10]"));   // the scales of an 8-bit displacement
    CB_CHECK_EQ(text(64, {0x62, 0xF2, 0x7D, 0x48, 0x21, 0x40, 0x01}), std::string("VPMOVSXBD ZMM0, xmmword ptr [RAX + 0x10]"));
    CB_CHECK_EQ(text(64, {0x62, 0xF1, 0x7E, 0x48, 0x2C, 0x40, 0x01}), std::string("VCVTTSS2SI EAX, dword ptr [RAX + 0x4]"));
    CB_CHECK_EQ(text(64, {0x62, 0xF1, 0x7C, 0x48, 0x11, 0x00}), std::string("VMOVUPS zmmword ptr [RAX], ZMM0"));
    CB_CHECK_EQ(text(32, {0xC4, 0xE3, 0x79, 0x69, 0xC2, 0x30}), std::string("VFMADDPD XMM0, XMM0, XMM2, XMM3"));
    CB_CHECK_EQ(text(32, {0xF0, 0x0F, 0x28, 0xC1}), std::string());   // LOCK before what cannot be locked
    CB_CHECK_EQ(text(64, {0xF0, 0x0F, 0x28, 0xC1}), std::string());
});

// L16: AVX10.2, and APX: the registers 16 to 31 (REX2 and EVEX), a third register for the result, the flags left alone, the conditional forms.
CB_TEST("decompile.sleigh_x86.avx10_and_apx", [] {
    CB_CHECK_EQ(text(64, {0x62, 0xF5, 0x7F, 0x08, 0x6D, 0xC1}), std::string("VCVTTSD2SIS EAX, XMM1"));
    CB_CHECK_EQ(text(32, {0x62, 0xF5, 0xFF, 0x08, 0x6D, 0xC1}), std::string("VCVTTSD2SIS EAX, XMM1"));
    CB_CHECK_EQ(text(64, {0x62, 0xF5, 0x7C, 0x48, 0x68, 0x01}), std::string("VCVTTPH2IBS ZMM0, zmmword ptr [RCX]"));
    CB_CHECK_EQ(text(64, {0xD5, 0x10, 0x31, 0xC0}), std::string("XOR R16D,EAX"));
    CB_CHECK_EQ(text(64, {0xD5, 0x08, 0x31, 0xC0}), std::string("XOR RAX,RAX"));
    CB_CHECK_EQ(text(64, {0xD5, 0xC0, 0xAF, 0xC1}), std::string("IMUL R16D,ECX"));   // the 0F map
    CB_CHECK_EQ(text(64, {0xD5, 0x19, 0x48, 0x89, 0xC1}), std::string());   // a REX after a REX2
    CB_CHECK_EQ(text(64, {0xD5, 0x00, 0x0F, 0x01, 0xC1}), std::string());   // an 0F after one
    CB_CHECK_EQ(text(64, {0xD5, 0x00, 0xA1, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11}), std::string("JMPABS 0x1122334455667788"));
    CB_CHECK_EQ(text(64, {0xD5, 0x18, 0x50}), std::string("PUSHP R16"));
    CB_CHECK_EQ(text(64, {0x62, 0xF4, 0x74, 0x18, 0x01, 0xC1}), std::string("ADD ECX, ECX, EAX"));
    CB_CHECK_EQ(text(64, {0x62, 0xF4, 0x74, 0x1C, 0x01, 0xC1}), std::string("ADD{NF} ECX, ECX, EAX"));
    CB_CHECK_EQ(text(64, {0x62, 0xF4, 0x74, 0x08, 0x01, 0xC1}), std::string());   // a third register named and not used
    CB_CHECK_EQ(text(64, {0x62, 0xF4, 0x64, 0x0A, 0x39, 0xC1}), std::string("CCMPT {DFV=SF,OF} ECX, EAX"));
    CB_CHECK_EQ(text(64, {0x62, 0xDC, 0x54, 0x00, 0xF7, 0xC1, 0x01, 0x02, 0x03, 0x04}), std::string("CTESTO {DFV=ZF,OF} R25D, 0x4030201"));
    CB_CHECK_EQ(text(64, {0x62, 0xF4, 0x7C, 0x1C, 0x40, 0xC1}), std::string("CFCMOVO EAX, EAX, ECX"));
    CB_CHECK_EQ(text(64, {0x62, 0xF4, 0x7F, 0x18, 0x42, 0xC1}), std::string("SETZUC CL"));
    CB_CHECK_EQ(text(64, {0x62, 0xF4, 0xF4, 0x18, 0xFF, 0xF2}), std::string("PUSH2P RCX, RDX"));
    CB_CHECK_EQ(text(64, {0x62, 0xF4, 0xFC, 0x18, 0x8F, 0xC1}), std::string("POP2P RAX, RCX"));
    CB_CHECK_EQ(text(64, {0x62, 0xFA, 0x7C, 0x08, 0xF2, 0xC1}), std::string("ANDN EAX, EAX, R17D"));
    CB_CHECK_EQ(text(32, {0xD5, 0x10, 0x31, 0xC0}), std::string("AAD 0x10"));   // 32-bit code has none of it
    CB_CHECK_EQ(text(32, {0x62, 0xF4, 0x7C, 0x08, 0x01, 0xC1}), std::string());
});

CB_TEST("decompile.sleigh_x86.detail_fields", [] {
    // mov dword ptr [esp + 8], 0xdeadbeef: the displacement at 3 (1 byte), the immediate at 4 (4 bytes), as Capstone says
    sl::Detail d = detail(32, {0xC7, 0x44, 0x24, 0x08, 0xEF, 0xBE, 0xAD, 0xDE});
    CB_CHECK(d.displacement() != nullptr && d.displacement()->offset == 3 && d.displacement()->size == 1 && d.displacement()->value == 8);
    CB_CHECK(d.immediate() != nullptr && d.immediate()->offset == 4 && d.immediate()->size == 4 && d.immediate()->value == 0xDEADBEEF);
    // [EBP] is mod 01 with a zero byte: a displacement of 0 the text does not show
    d = detail(32, {0x8B, 0x45, 0x00});
    CB_CHECK(d.displacement() != nullptr && d.displacement()->offset == 2 && d.displacement()->size == 1 && d.displacement()->value == 0);
    d = detail(32, {0x8B, 0x80, 0, 0, 0, 0});   // [EAX] with a 4-byte zero (a relocation's place)
    CB_CHECK(d.displacement() != nullptr && d.displacement()->offset == 2 && d.displacement()->size == 4);
    d = detail(32, {0x8B, 0x00});
    CB_CHECK(d.displacement() == nullptr && d.immediate() == nullptr);
    d = detail(32, {0xE8, 0x10, 0, 0, 0});   // a call's offset is its immediate
    CB_CHECK(d.immediate() != nullptr && d.immediate()->offset == 1 && d.immediate()->size == 4);
    d = detail(16, {0xC7, 0x06, 0x12, 0x34, 0x56, 0x78});
    CB_CHECK(d.displacement() != nullptr && d.displacement()->offset == 2 && d.displacement()->size == 2);
    CB_CHECK(d.immediate() != nullptr && d.immediate()->offset == 4 && d.immediate()->size == 2);
    d = detail(64, {0x48, 0xB8, 1, 2, 3, 4, 5, 6, 7, 8});
    CB_CHECK(d.immediate() != nullptr && d.immediate()->offset == 2 && d.immediate()->size == 8);
});

CB_TEST("decompile.sleigh_x86.detail_operands", [] {
    sl::Detail e = detail(32, {0xC8, 0x1C, 0x00, 0x10});   // enter 0x1c, 0x10: the level is a value the p-code computes
    CB_CHECK(e.operands.size() == 2 && e.operands[0].value == 0x1C && e.operands[1].value == 0x10);
    e = detail(16, {0x8D, 0x86, 0x62, 0xFF});   // lea ax, [bp - 0x9e]: 16-bit code prints the displacement unsigned
    CB_CHECK(e.operands.size() == 2 && e.operands[1].memory.base == "BP" && e.operands[1].memory.displacement == -0x9E);
    e = detail(32, {0xA5});   // movsd: its operands are memory at ES:EDI and ESI
    CB_CHECK(e.operands.size() == 2 && e.operands[0].kind == sl::OperandKind::Memory && e.operands[0].memory.base == "EDI" &&
             e.operands[0].memory.segment == "ES" && e.operands[1].memory.base == "ESI");
    sl::Detail d = detail(32, {0x8B, 0x04, 0x85, 0x78, 0x56, 0x34, 0x12});   // mov eax, [eax*4 + 0x12345678]
    CB_CHECK_EQ(d.operands.size(), 2u);
    CB_CHECK(d.operands[0].kind == sl::OperandKind::Register && d.operands[0].reg == "EAX" && d.operands[0].written);
    CB_CHECK(d.operands[1].kind == sl::OperandKind::Memory && d.operands[1].size == 4 && d.operands[1].memory.base.empty());
    CB_CHECK(d.operands[1].memory.index == "EAX" && d.operands[1].memory.scale == 4 && d.operands[1].memory.displacement == 0x12345678);
    d = detail(32, {0x64, 0x8B, 0x48, 0xF0});   // mov ecx, fs:[eax - 0x10]
    CB_CHECK_EQ(d.operands.size(), 2u);
    CB_CHECK(d.operands[1].memory.segment == "FS" && d.operands[1].memory.base == "EAX" && d.operands[1].memory.displacement == -0x10);
    d = detail(32, {0x83, 0xC4, 0xF0});   // add esp, -0x10
    CB_CHECK(d.operands.size() == 2 && d.operands[1].kind == sl::OperandKind::Immediate && d.operands[1].value == 0xFFFFFFF0u);
    d = detail(32, {0xE8, 0x10, 0, 0, 0});
    CB_CHECK(d.operands.size() == 1 && d.operands[0].kind == sl::OperandKind::Immediate && d.operands[0].value == kBase + 0x15);
    d = detail(32, {0x8D, 0x4C, 0x24, 0x04});   // lea ecx, [esp + 4]: an address, read from nowhere
    CB_CHECK(d.operands.size() == 2 && d.operands[1].kind == sl::OperandKind::Memory && !d.operands[1].read);
});

CB_TEST("decompile.sleigh_x86.detail_registers", [] {
    sl::Detail d = detail(32, {0x0F, 0xA2});   // cpuid
    CB_CHECK(has(d.reads, "EAX") && !has(d.reads, "EBX"));
    CB_CHECK(has(d.writes, "EAX") && has(d.writes, "EBX") && has(d.writes, "ECX") && has(d.writes, "EDX"));
    d = detail(32, {0xB8, 1, 0, 0, 0});   // mov eax, 1 reads no register
    CB_CHECK(d.reads.empty() && has(d.writes, "EAX"));
    d = detail(32, {0xF7, 0xD8});   // neg eax: the flags are registers
    CB_CHECK(has(d.reads, "EAX") && has(d.writes, "CF") && has(d.writes, "ZF"));
    d = detail(32, {0x72, 0x00});   // jc reads CF
    CB_CHECK(has(d.reads, "CF"));
    d = detail(64, {0x62, 0x52, 0x7D, 0x48, 0x7C, 0xD1});   // vpbroadcastd zmm10, r9d: reads its source; the scratch registers are not named
    CB_CHECK(has(d.reads, "R9D") && has(d.writes, "ZMM10") && !has(d.writes, "ZmmResult"));
    d = detail(64, {0xC5, 0xF8, 0x28, 0xF0});   // vmovaps xmm6, xmm0: VEX zeroes the rest of ZMM6
    CB_CHECK(has(d.reads, "XMM0") && has(d.writes, "ZMM6") && !has(d.writes, "XMM6"));
});

}  // namespace
}  // namespace cb
