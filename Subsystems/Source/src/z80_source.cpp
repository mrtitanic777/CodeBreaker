// source/z80_source.cpp -- see z80_source.hpp.

#include "source/z80_source.hpp"

#include <cctype>
#include <format>
#include <optional>

#include "core/error.hpp"
#include "core/text.hpp"
#include "core/ascii.hpp"
#include "source/described_source.hpp"
#include "source/processors.hpp"

namespace cb::source::z80_source {
namespace {

namespace z80 = decompile::z80;
namespace iw = image_writer;

const processors::Processor& z80_cpu() {
    static const processors::Processor& cpu = processors::find("z80");
    return cpu;
}

using cb::text::is_word;

// The instruction's bytes as the description reads and assembles them again, when they come out the same.
std::optional<std::string> z80s_described(const z80::Insn& insn) { return described_source::checked_text(z80_cpu(), insn.bytes(), insn.pc, insn.size); }

}  // namespace

std::string code(const z80::Insn& insn, const decompile::AddressLabels& names, const iw::Names& ports) {
    return code(insn, names, ports, dialect::find("sleigh"));
}

std::string code(const z80::Insn& insn, const decompile::AddressLabels& names, const iw::Names& ports, const dialect::Dialect& dialect) {
    std::optional<std::string> described = z80s_described(insn);
    if (!described) {
        std::string bytes;
        for (const std::uint8_t b : insn.bytes()) bytes += std::format("{}0x{:02x}", bytes.empty() ? "" : ",", b);
        const std::vector<processors::Line> lines = processors::read_described(z80_cpu(), insn.bytes(), insn.pc, 1);
        const std::string said = !lines.empty() && !lines[0].text.starts_with(".d") ? lines[0].text : z80::plain_text(insn);
        return dialect.line(".byte " + bytes) + "  ; " + dialect.instruction(said);
    }
    std::string out = std::move(*described);
    // the address operand (an nn or an e of the pattern) by its name, the port of IN A,(n) and OUT (n),A by its
    std::size_t k = 0;
    const std::string& pattern = insn.pattern;
    for (std::size_t i = 0; i < pattern.size();) {
        if (!is_word(pattern[i])) {
            ++i;
            continue;
        }
        std::size_t end = i;
        while (end < pattern.size() && is_word(pattern[end])) ++end;
        const std::string_view w = std::string_view(pattern).substr(i, end - i);
        i = end;
        if (w != "nn" && w != "n" && w != "d" && w != "e") continue;
        if (k >= insn.value_count) break;
        const std::uint32_t v = static_cast<std::uint32_t>(insn.values[k++]);
        if (w == "nn" || w == "e") {
            if (const auto named = names.find(v); named != names.end()) out = described_source::name_number(out, v, named->second, false);
        } else if (w == "n" && (pattern == "OUT (n),A" || pattern == "IN A,(n)")) {
            if (const auto named = ports.find(v); named != ports.end()) out = described_source::name_number(out, v, named->second, true);
        }
    }
    return dialect.instruction(out);
}

std::optional<std::uint32_t> forward_reference(const z80::Insn& insn, const decompile::AddressLabels& names, const std::set<std::uint32_t>& constants) {
    const std::string& pattern = insn.pattern;
    const std::size_t space = pattern.find(' ');
    if (space == std::string::npos) return std::nullopt;
    std::size_t k = 0;
    for (std::size_t i = space; i < pattern.size();) {
        if (!is_word(pattern[i])) {
            ++i;
            continue;
        }
        std::size_t end = i;
        while (end < pattern.size() && is_word(pattern[end])) ++end;
        const std::string_view w = std::string_view(pattern).substr(i, end - i);
        if (w == "nn" || w == "e") {
            if (k >= insn.value_count) return std::nullopt;
            const std::uint32_t v = static_cast<std::uint32_t>(insn.values[k]);
            const bool behind_a_word = pattern.substr(space, i - space).find_first_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") != std::string::npos;
            if (behind_a_word && v > insn.pc && names.contains(v) && !constants.contains(v)) return v;
            return std::nullopt;
        }
        if (w == "n" || w == "d") ++k;
        i = end;
    }
    return std::nullopt;
}

std::vector<std::string> data_lines(ByteView data) {
    return described_source::data_lines(data);
}

std::vector<std::string> data_lines(ByteView data, const dialect::Dialect& dialect) { return dialect.data_lines(data); }

std::string equ(const std::string& name, std::uint32_t value, unsigned digits) { return described_source::equ(name, value, digits); }

std::string equ(const std::string& name, std::uint32_t value, unsigned digits, const dialect::Dialect& dialect) {
    return dialect.line(described_source::equ(name, value, digits));
}

Bytes assemble(std::string_view source, const std::filesystem::path& folder) { return described_source::assemble(z80_cpu(), source, folder); }

Bytes assemble(std::string_view source, const std::filesystem::path& folder, const dialect::Dialect& dialect) {
    return described_source::assemble(z80_cpu(), dialect.parse(source), folder);
}

}  // namespace cb::source::z80_source
