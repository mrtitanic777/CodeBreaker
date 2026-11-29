// recompile/emit.cpp -- see emit.hpp.
#include "recompile/emit.hpp"

#include <array>
#include <format>
#include <set>
#include <string_view>

namespace cb::recompile::emit {
namespace {

// The branch fields of an instruction word.
constexpr std::uint32_t op(std::uint32_t w) { return (w >> 26) & 0x3F; }
constexpr bool links(std::uint32_t w) { return (w & 1) != 0; }
constexpr std::int32_t branch_offset(std::uint32_t w) { return static_cast<std::int32_t>(((w & 0x3FFFFFC) ^ 0x2000000) - 0x2000000); }   // b
constexpr std::int32_t cond_offset(std::uint32_t w) { return static_cast<std::int32_t>(((w & 0xFFFC) ^ 0x8000) - 0x8000); }           // bc
constexpr std::uint32_t kOpB = 0x12, kOpBc = 0x10;

std::string label(std::uint64_t address) { return std::format("loc_{:X}", address); }
// (the log shows a word as memory holds it, as XenonRecomp's did)
constexpr std::uint32_t swapped(std::uint32_t w) { return (w >> 24) | ((w >> 8) & 0xFF00) | ((w << 8) & 0xFF0000) | (w << 24); }

// The flush mode the function's code last set (unknown at its start and at every label: anything may jump there).
enum class Csr { Unknown, Fpu, Vmx };

// The locals a function's registers became, in the order they are declared.
struct Locals {
    bool ctr = false, xer = false, reserved = false, env = false, temp = false, vtemp = false, ea = false;
    std::array<bool, 8> cr{};
    std::array<bool, 32> r{}, f{};
    std::array<bool, 128> v{};

    std::string declarations() const {
        std::string out;
        if (ctr) out += "\tPPCRegister ctr{};\n";
        if (xer) out += "\tPPCXERRegister xer{};\n";
        if (reserved) out += "\tPPCRegister reserved{};\n";
        for (std::size_t i = 0; i < cr.size(); ++i) {
            if (cr[i]) out += std::format("\tPPCCRRegister cr{}{{}};\n", i);
        }
        for (std::size_t i = 0; i < r.size(); ++i) {
            if (r[i]) out += std::format("\tPPCRegister r{}{{}};\n", i);
        }
        for (std::size_t i = 0; i < f.size(); ++i) {
            if (f[i]) out += std::format("\tPPCRegister f{}{{}};\n", i);
        }
        for (std::size_t i = 0; i < v.size(); ++i) {
            if (v[i]) out += std::format("\tPPCVRegister v{}{{}};\n", i);
        }
        if (env) out += "\tPPCContext env{};\n";
        if (temp) out += "\tPPCRegister temp{};\n";
        if (vtemp) out += "\tPPCVRegister vTemp{};\n";
        if (ea) out += "\tuint32_t ea{};\n";
        return out;
    }
};

class Writer {
public:
    Writer(const Function& fn, const Program& program) : fn_(fn), program_(program) {}

    std::optional<std::string> write() {
        const std::uint64_t end = std::uint64_t(fn_.base) + fn_.size;

        // every branch target in the function, and every case of a switch table, is a label
        std::set<std::uint64_t> labels;
        for (std::size_t i = 0; i < fn_.words.size(); ++i) {
            const std::uint64_t at = fn_.base + 4 * i;
            const std::uint32_t w = fn_.words[i].word;
            if (!links(w)) {
                if (op(w) == kOpB) labels.insert(at + branch_offset(w));
                else if (op(w) == kOpBc) labels.insert(at + cond_offset(w));
            }
            if (const auto t = program_.switch_tables.find(static_cast<std::uint32_t>(at)); t != program_.switch_tables.end()) {
                labels.insert(t->second.labels.begin(), t->second.labels.end());
            }
        }

        std::string body;
        const Word* last = nullptr;
        for (std::size_t i = 0; i < fn_.words.size(); ++i) {
            const std::uint32_t at = static_cast<std::uint32_t>(fn_.base + 4 * i);
            if (labels.count(at)) {
                body += label(at) + ":\n";
                csr_ = Csr::Unknown;
            }
            if (!pending_) {
                if (const auto t = program_.switch_tables.find(at); t != program_.switch_tables.end()) pending_ = &t->second;
            }
            const Word& word = fn_.words[i];
            last = &word;
            if (!word.decoded) {
                body += "\t// " + word.operands + "\n";
                if (word.word != 0 && program_.warn) program_.warn(std::format("Unable to decode instruction {:X} at {:X}", swapped(word.word), at));
                continue;
            }
            if (word.mnemonic == "bctr" && i > 0 && (fn_.words[i - 1].word == 0x38800007 || fn_.words[i - 1].word == 0x60000000) && !pending_ &&
                program_.warn) {
                program_.warn(std::format("Found a switch jump table at {:X} with no switch table entry present", at));
            }
            body += std::format("\t// {} {}\n", word.mnemonic, word.operands);
            const std::uint32_t next = i + 1 < fn_.words.size() ? fn_.words[i + 1].word : fn_.word_after;
            const std::optional<Translated> t = program_.translate ? program_.translate(at, word.word, next, names_) : std::nullopt;
            if (!t) return std::nullopt;
            if (t->fpu) flush_mode(body, false);
            else if (t->vmx) flush_mode(body, true);
            body += t->text;
        }

        // A function that ends on an instruction the processor can step past (a call, a conditional branch) runs on into the
        // function after it, as on the console.
        if (last != nullptr && last->decoded && !last->ends_flow) {
            if (const auto next = program_.functions.find(static_cast<std::uint32_t>(end)); next != program_.functions.end()) {
                body += std::format("\t// falls through to {}\n", next->second);
                body += std::format("\t{}(ctx, base);\n", next->second);
                body += "\treturn;\n";
            }
        }
        body += "}\n\n";

        std::string out = std::format("__attribute__((alias(\"__imp__{0}\"))) PPC_WEAK_FUNC({0});\n", fn_.name);
        out += std::format("PPC_FUNC_IMPL(__imp__{}) {{\n", fn_.name);
        out += "\tPPC_FUNC_PROLOGUE();\n";
        out += locals_.declarations();
        out += body;
        return out;
    }

private:
    const Function& fn_;
    const Program& program_;
    Locals locals_;
    Csr csr_ = Csr::Unknown;
    const SwitchTable* pending_ = nullptr;   // the switch table of the next bctr

    const Registers& regs() const { return fn_.registers; }

    std::string r(std::size_t i) {
        if ((regs().non_argument_as_local && (i == 0 || i == 2 || i == 11 || i == 12)) || (regs().non_volatile_as_local && i >= 14)) {
            locals_.r[i] = true;
            return std::format("r{}", i);
        }
        return std::format("ctx.r{}", i);
    }
    std::string f(std::size_t i) {
        if ((regs().non_argument_as_local && i == 0) || (regs().non_volatile_as_local && i >= 14)) {
            locals_.f[i] = true;
            return std::format("f{}", i);
        }
        return std::format("ctx.f{}", i);
    }
    std::string v(std::size_t i) {
        if ((regs().non_argument_as_local && i >= 32 && i <= 63) ||
            (regs().non_volatile_as_local && ((i >= 14 && i <= 31) || (i >= 64 && i <= 127)))) {
            locals_.v[i] = true;
            return std::format("v{}", i);
        }
        return std::format("ctx.v{}", i);
    }
    std::string cr(std::size_t i) {
        if (regs().cr_as_local) {
            locals_.cr[i] = true;
            return std::format("cr{}", i);
        }
        return std::format("ctx.cr{}", i);
    }
    std::string local_or(bool local, bool& used, const char* name, const char* field) {
        if (local) {
            used = true;
            return name;
        }
        return field;
    }
    std::string env() {
        locals_.env = true;
        return "env";
    }
    std::string temp() {
        locals_.temp = true;
        return "temp";
    }

    void flush_mode(std::string& out, bool vmx) {
        const Csr want = vmx ? Csr::Vmx : Csr::Fpu;
        if (csr_ == want) return;
        out += std::format("\tctx.fpscr.{}FlushMode{}();\n", vmx ? "enable" : "disable", csr_ != Csr::Unknown ? "Unconditional" : "");
        csr_ = want;
    }

    // A call of the function at `address`.
    std::string call(std::uint32_t address) {
        if (program_.longjmp != 0 && address == program_.longjmp) {
            return std::format("\tlongjmp(*reinterpret_cast<jmp_buf*>(PPC_HOST({}.u32)), {}.s32);\n", r(3), r(4));
        }
        if (program_.setjmp != 0 && address == program_.setjmp) {
            std::string out = std::format("\t{} = ctx;\n", env());
            out += std::format("\t{}.s64 = setjmp(*reinterpret_cast<jmp_buf*>(PPC_HOST({}.u32)));\n", temp(), r(3));
            out += std::format("\tif ({}.s64 != 0) ctx = {};\n", temp(), env());
            out += std::format("\t{} = {};\n", r(3), temp());
            return out;
        }
        if (const auto target = program_.functions.find(address); target != program_.functions.end()) {
            const std::string& name = target->second;
            if (regs().non_volatile_as_local && (name.starts_with("__rest") || name.starts_with("__save"))) {
                // The registers are locals, so nothing to save or restore. __savegprlr_N also stores the return address (mflr r12
                // before the call) at the incoming SP - 8: kept, since stack walks (exception dispatch, backtraces) read it there.
                if (!regs().skip_lr && name.starts_with("__savegprlr")) return std::format("\tPPC_STORE_U32({}.u32 - 8, {}.u32);\n", r(1), r(12));
                return {};
            }
            return std::format("\t{}(ctx, base);\n", name);
        }
        // No function is known there: through the indirect-call table, so the call happens if the runtime has one at the address
        // and fails loudly if it has none.
        if (program_.warn) program_.warn(std::format("WARNING: {:X} branches to {:X}, where no function is known", fn_.base, address));
        return std::format("\tPPC_CALL_INDIRECT_FUNC(0x{:X}u); // no function known at {:X}\n", address, address);
    }

    bool inside(std::uint64_t address) const { return address >= fn_.base && address < std::uint64_t(fn_.base) + fn_.size; }

    std::string jump(std::uint32_t target) {
        if (!inside(target)) return call(target) + "\treturn;\n";
        return std::format("\tgoto {};\n", label(target));
    }

    std::string jump_indirect(const std::string& value) {
        if (pending_ == nullptr) return std::format("\tPPC_CALL_INDIRECT_FUNC({});\n\treturn;\n", value);
        const std::uint64_t end = std::uint64_t(fn_.base) + fn_.size;
        std::string out = std::format("\tswitch ({}.u32) {{\n", r(pending_->index_register));
        for (std::size_t i = 0; i < pending_->labels.size(); ++i) {
            out += std::format("\tcase {}:\n", i);
            const std::uint64_t to = pending_->labels[i];
            if (to == end) {
                out += std::format("\t\tPPC_CALL_INDIRECT_FUNC({});\n", value);
                out += "\t\treturn;\n";
            } else if (to < fn_.base || to > end) {
                out += std::format("\t\t// ERROR: 0x{:X}\n", to);
                if (program_.warn) program_.warn(std::format("ERROR: Switch case at {:X} is trying to jump outside function: {:X}", fn_.base, to));
                out += "\t\treturn;\n";
            } else {
                out += std::format("\t\tgoto {};\n", label(to));
            }
        }
        out += "\tdefault:\n";
        out += std::format("\t\tPPC_CALL_INDIRECT_FUNC({});\n", value);
        out += "\t\treturn;\n";
        out += "\t}\n";
        pending_ = nullptr;
        return out;
    }

public:
    const Names names_{
        [this](std::size_t i) { return r(i); },
        [this](std::size_t i) { return f(i); },
        [this](std::size_t i) { return v(i); },
        [this](std::size_t i) { return cr(i); },
        [this] { return local_or(regs().ctr_as_local, locals_.ctr, "ctr", "ctx.ctr"); },
        [this] { return local_or(regs().xer_as_local, locals_.xer, "xer", "ctx.xer"); },
        [this] { return regs().skip_lr ? std::string() : std::string("ctx.lr"); },
        [this] { return regs().skip_msr ? std::string() : std::string("ctx.msr"); },
        [this] { return local_or(regs().reserved_as_local, locals_.reserved, "reserved", "ctx.reserved"); },
        [this](std::uint32_t t) { return jump(t); },
        [this](std::uint32_t t) {
            std::string text = call(t);
            csr_ = Csr::Unknown;   // (the call could change it)
            return text;
        },
        [this](const std::string& value) {
            csr_ = Csr::Unknown;
            return std::format("\tPPC_CALL_INDIRECT_FUNC({});\n", value);
        },
        [this](const std::string& value) { return jump_indirect(value); },
    };
};

}  // namespace

std::optional<std::string> write_function(const Function& fn, const Program& program) {
    Writer writer(fn, program);
    return writer.write();
}

std::vector<File> write_files(const Settings& settings, const Layout& layout, std::size_t count, const std::function<std::string(std::size_t)>& function,
                              const std::function<void(const std::string&)>& progress) {
    std::vector<File> files;
    {
        std::string t = "#pragma once\n#ifndef PPC_CONFIG_H_INCLUDED\n#define PPC_CONFIG_H_INCLUDED\n\n";
        if (settings.skip_lr) t += "#define PPC_CONFIG_SKIP_LR\n";
        if (settings.ctr_as_local) t += "#define PPC_CONFIG_CTR_AS_LOCAL\n";
        if (settings.xer_as_local) t += "#define PPC_CONFIG_XER_AS_LOCAL\n";
        if (settings.reserved_as_local) t += "#define PPC_CONFIG_RESERVED_AS_LOCAL\n";
        if (settings.skip_msr) t += "#define PPC_CONFIG_SKIP_MSR\n";
        if (settings.cr_as_local) t += "#define PPC_CONFIG_CR_AS_LOCAL\n";
        if (settings.non_argument_as_local) t += "#define PPC_CONFIG_NON_ARGUMENT_AS_LOCAL\n";
        if (settings.non_volatile_as_local) t += "#define PPC_CONFIG_NON_VOLATILE_AS_LOCAL\n";
        t += "\n";
        t += std::format("#define PPC_IMAGE_BASE 0x{:X}ull\n#define PPC_IMAGE_SIZE 0x{:X}ull\n", layout.image_base, layout.image_size);
        t += std::format("#define PPC_CODE_BASE 0x{:X}ull\n#define PPC_CODE_SIZE 0x{:X}ull\n", layout.code_begin, layout.code_end - layout.code_begin);
        t += "\n#ifdef PPC_INCLUDE_DETAIL\n#include \"ppc_detail.h\"\n#endif\n\n#endif\n";
        files.push_back({"ppc_config.h", std::move(t)});
    }
    files.push_back({"ppc_context.h", "#pragma once\n#include \"ppc_config.h\"\n\n" + layout.context_header});
    {
        std::string t = "#pragma once\n\n#include \"ppc_config.h\"\n#include \"ppc_context.h\"\n\n";
        for (const auto& [address, name] : layout.symbols) t += std::format("PPC_EXTERN_FUNC({});\n", name);
        files.push_back({"ppc_recomp_shared.h", std::move(t)});
    }
    {
        std::string t = std::format("#include \"ppc_recomp_shared.h\"\n\nPPCFuncMapping PPCFuncMappings{}[] = {{\n", layout.symbol_suffix);
        for (const auto& [address, name] : layout.symbols) t += std::format("\t{{ 0x{:X}, {} }},\n", address, name);
        t += "\t{ 0, nullptr }\n};\n";
        files.push_back({"ppc_func_mapping.cpp", std::move(t)});
    }
    std::string out;
    std::size_t index = 0;
    const auto save = [&] {
        if (out.empty()) return;
        files.push_back({std::format("ppc_recomp.{}.cpp", index++), std::move(out)});
        out.clear();
    };
    for (std::size_t i = 0; i < count; ++i) {
        if (i % 256 == 0) {
            save();
            out = "#include \"ppc_recomp_shared.h\"\n\n";
        }
        if (progress && (i % 2048 == 0 || i == count - 1)) {
            progress(std::format("Recompiling functions... {}%", static_cast<float>(i + 1) / static_cast<float>(count) * 100.0f));
        }
        out += function(i);
    }
    save();
    return files;
}

}  // namespace cb::recompile::emit
