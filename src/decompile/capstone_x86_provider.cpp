#include "decompile/capstone_x86_provider.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <unordered_map>
#include <string>
#include <utility>
#include <vector>

#include "base/config.hpp"
#include "core/capstone_api.hpp"
#include "core/env.hpp"
#include "decompile/engine/capstone_x86.hh"
#include "decompile/engine/sleigh_reader.hh"

namespace cb::decompile {

namespace {

namespace sl = sleigh;
namespace cx = sleigh::capstone_x86;

std::filesystem::path languages() {
    if (const auto env = cb::env::path("CB_LANGUAGES_DIR")) return *env;
    return config::current().checkout_root() / "src" / "decompile" / "engine" / "languages";
}

// A reader per thread and mode: reading a description costs more than any listing, and a reader holds the translator's state.
const sl::Reader* reader(unsigned bits) {
    thread_local std::map<unsigned, std::unique_ptr<sl::Reader>> readers;
    auto& r = readers[bits];
    if (!r) {
        try {
            const std::filesystem::path dir = languages();
            if (bits == 64)
                r = std::make_unique<sl::Reader>(dir / "x86-64.sla", std::vector<std::pair<std::string, int>>{{"longMode", 1}, {"bit64", 1}, {"addrsize", 2}, {"opsize", 1}});
            else if (bits == 32)
                r = std::make_unique<sl::Reader>(dir / "x86.sla", std::vector<std::pair<std::string, int>>{{"addrsize", 1}, {"opsize", 1}});
            else
                r = std::make_unique<sl::Reader>(dir / "x86.sla", std::vector<std::pair<std::string, int>>{{"addrsize", 0}, {"opsize", 0}});
        } catch (const std::exception&) {
            return nullptr;
        }
    }
    return r.get();
}

bool ready(unsigned bits) { return reader(bits) != nullptr; }

// The part of cs_detail that is x86's: the registers and groups before the union, then the union's x86 member.
std::size_t x86_detail_bytes(const cs_detail& d) {
    return static_cast<std::size_t>(reinterpret_cast<const char*>(&d.x86 + 1) - reinterpret_cast<const char*>(&d));
}

// Instructions already read, by their bytes: an x86 instruction is decided by its own bytes, so one met again (a push, a mov from
// the frame) is copied, not read again. Only those that do not depend on where they are (no branch target), a few thousand per
// thread and mode (cleared when full).
struct Kept {
    unsigned id = 0;
    std::uint16_t size = 0;
    char mnemonic[CS_MNEMONIC_SIZE]{};
    char op_str[160]{};
    bool has_detail = false;
    std::vector<char> detail;   // x86_detail_bytes of it
};
constexpr std::size_t kKeep = 8192;

std::unordered_map<std::string, Kept>& kept(unsigned bits) {
    thread_local std::unordered_map<std::string, Kept> by_mode[3];
    return by_mode[bits == 16 ? 0 : bits == 32 ? 1 : 2];
}

bool decode(unsigned bits, bool detail, const std::uint8_t* code, std::size_t size, std::uint64_t address, cs_insn* insn) {
    const std::size_t window = size < 16 ? size : 16;
    auto& cache = kept(bits);
    for (std::size_t n = 1; n <= window && n <= 15; ++n) {
        const auto hit = cache.find(std::string(reinterpret_cast<const char*>(code), n));
        if (hit == cache.end()) continue;
        const Kept& k = hit->second;
        if (detail && insn->detail != nullptr && !k.has_detail) break;   // (read again, with its detail this time)
        insn->id = k.id;
        insn->address = address;
        insn->size = k.size;
        std::memset(insn->bytes, 0, sizeof insn->bytes);
        std::memcpy(insn->bytes, code, k.size);
        std::memcpy(insn->mnemonic, k.mnemonic, sizeof insn->mnemonic);
        std::memcpy(insn->op_str, k.op_str, sizeof insn->op_str);
        if (detail && insn->detail != nullptr) {
            std::memset(insn->detail, 0, sizeof *insn->detail);
            std::memcpy(insn->detail, k.detail.data(), k.detail.size());
        }
        return true;
    }
    const sl::Reader* r = reader(bits);
    if (r == nullptr) return false;
    const sl::Detail d = r->detail(code, window, address, address);
    if (d.instruction.length == 0 || d.instruction.length > window) return false;
    const cx::Text t = cx::text(d, code, bits);
    insn->id = t.id;
    insn->address = address;
    insn->size = static_cast<std::uint16_t>(d.instruction.length);
    std::memset(insn->bytes, 0, sizeof insn->bytes);
    std::memcpy(insn->bytes, code, d.instruction.length < sizeof insn->bytes ? d.instruction.length : sizeof insn->bytes);
    std::snprintf(insn->mnemonic, sizeof insn->mnemonic, "%s", t.mnemonic.c_str());
    std::snprintf(insn->op_str, sizeof insn->op_str, "%s", t.op_str.c_str());
    if (detail && insn->detail != nullptr) cx::fill_detail(d, t, code, bits, insn->detail);
    if (d.instruction.flow == sl::Flow::Next) {
        if (cache.size() >= kKeep) cache.clear();
        Kept& k = cache[std::string(reinterpret_cast<const char*>(code), d.instruction.length)];
        k.id = insn->id;
        k.size = insn->size;
        std::memcpy(k.mnemonic, insn->mnemonic, sizeof k.mnemonic);
        std::memcpy(k.op_str, insn->op_str, sizeof k.op_str);
        k.has_detail = detail && insn->detail != nullptr;
        if (k.has_detail) k.detail.assign(reinterpret_cast<const char*>(insn->detail), reinterpret_cast<const char*>(insn->detail) + x86_detail_bytes(*insn->detail));
        else k.detail.clear();
    }
    return true;
}

const char* register_name(unsigned bits, unsigned id) {
    if (id == X86_REG_EFLAGS) return bits == 64 ? "rflags" : bits == 32 ? "eflags" : "flags";   // (Capstone names it by the mode)
    return cx::register_name(id);
}
const char* instruction_name(unsigned id) { return cx::instruction_name(id); }

}  // namespace

void install_capstone_x86() {
    disasm::capstone::X86Provider p;
    p.ready = ready;
    p.decode = decode;
    p.register_name = register_name;
    p.instruction_name = instruction_name;
    p.registers_accessed = cx::registers_accessed;
    disasm::capstone::install_x86(p);
}

}  // namespace cb::decompile
