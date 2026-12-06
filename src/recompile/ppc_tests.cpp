// recompile/ppc_tests.cpp -- see ppc_tests.hpp.
#include "recompile/ppc_tests.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <string_view>

#include "core/text.hpp"
#include "recompile/function_list.hpp"

namespace cb::recompile::ppc_tests {

namespace {

std::uint32_t word_at(const Bytes& code, std::size_t at) {
    return (std::uint32_t{code[at]} << 24) | (std::uint32_t{code[at + 1]} << 16) | (std::uint32_t{code[at + 2]} << 8) | code[at + 3];
}

// The test's functions: from each word that is not zero, as far as its blocks reach (XenonAnalyse's Function::Analyze, as the test
// recompiler split them). -> start -> size.
std::map<std::uint32_t, std::uint32_t> functions_of(const Bytes& code, const driver::WordDecoder& decode) {
    discover::Memory memory;
    memory.base = 0;
    memory.bytes.assign(code.begin(), code.end());
    memory.sections.push_back({".text", 0, static_cast<std::uint32_t>(code.size()), true});
    const discover::Decodes decodes = [&decode](std::uint32_t word) { return decode(0, word).decoded; };
    std::map<std::uint32_t, std::uint32_t> out;
    const std::uint32_t end = static_cast<std::uint32_t>(code.size() - code.size() % 4);
    for (std::uint32_t at = 0; at < end;) {
        if (word_at(code, at) == 0) {
            at += 4;
            continue;
        }
        std::uint32_t size = discover::analyze_size(memory, at, end - at, decodes);
        size = std::max<std::uint32_t>(4, std::min(size, end - at));
        out.emplace(at, size);
        at += size;
    }
    return out;
}

// The label of each address of the listing ("00100008 <test_add_2>:"), the address as it is in the object (the listing's less 0x100000).
std::map<std::string, std::uint32_t> labels_of(std::string_view listing) {
    std::map<std::string, std::uint32_t> out;
    for (const std::string_view line : text::lines(listing)) {
        const std::size_t space = line.find(' '), close = line.find('>');
        if (space == std::string_view::npos || close == std::string_view::npos || close < space + 2) continue;
        std::uint32_t address = 0;
        const auto [p, ec] = std::from_chars(line.data(), line.data() + space, address, 16);
        if (ec != std::errc() || p != line.data() + space) continue;
        out.emplace(std::string(line.substr(space + 2, close - space - 2)), address & 0xFFFFF);
    }
    return out;
}

// The source's lines, each without its leading and trailing spaces, read one at a time.
class Lines {
public:
    explicit Lines(std::string_view text) {
        for (const std::string_view line : text::lines(text)) {
            std::string_view s = line;
            while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
            while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
            lines_.emplace_back(s);
        }
    }
    bool next() {
        if (at_ >= lines_.size()) return false;
        str = lines_[at_++];
        return true;
    }
    std::string str;

private:
    std::vector<std::string> lines_;
    std::size_t at_ = 0;
};

// "#_ REGISTER_IN v3 [00000001, 00000002, 00000003, 00000004]" -> the four words, most significant first.
std::vector<std::string> vector_words(const std::string& str, std::size_t from) {
    const std::size_t open = str.find('[', from), c0 = str.find(',', open + 1), c1 = str.find(',', c0 + 1), c2 = str.find(',', c1 + 1),
                      close = str.find(']', c2 + 1);
    return {str.substr(open + 1, c0 - open - 1), str.substr(c0 + 2, c1 - c0 - 2), str.substr(c1 + 2, c2 - c1 - 2), str.substr(c2 + 2, close - c2 - 2)};
}

// The register and the value of "#_ REGISTER_IN r3 1" from the word after `key`.
std::pair<std::string, std::size_t> register_of(const std::string& str, std::size_t key) {
    const std::size_t space = str.find(' ', key), second = str.find(' ', space + 1);
    return {str.substr(space + 1, second - space - 1), second};
}

// The bytes of "#_ MEMORY_IN 10000 00 01 02" as (offset, two hex digits).
std::pair<std::string, std::vector<std::string>> memory_of(const std::string& str, std::size_t key) {
    const std::size_t space = str.find(' ', key), second = str.find(' ', space + 1);
    std::vector<std::string> bytes;
    for (std::size_t i = second + 1; i < str.size(); ++i) {
        if (str[i] == ' ') continue;
        bytes.push_back(str.substr(i, 2));
        ++i;
    }
    return {str.substr(space + 1, second - space - 1), bytes};
}

}  // namespace

Program write(const std::vector<Test>& tests, const emit::Translator& translate, const driver::WordDecoder& decode) {
    Program program;
    std::map<std::string, std::set<std::uint32_t>> written;   // the test -> its functions written
    for (const Test& test : tests) {
        const std::map<std::uint32_t, std::uint32_t> functions = functions_of(test.code, decode);
        emit::Program shared;
        for (const auto& [base, size] : functions) shared.functions.emplace(base, std::format("{}_{:X}", test.name, base));
        shared.translate = translate;
        shared.warn = [&program, &test](const std::string& line) { program.log.push_back(test.name + ": " + line); };
        std::string text = "#define PPC_CONFIG_H_INCLUDED\n#include <ppc_context.h>\n\n#define __builtin_debugtrap()\n\n";
        for (const auto& [base, name] : shared.functions) text += std::format("PPC_EXTERN_FUNC({});\n", name);
        text += "\n";
        std::string bodies;
        bool whole = true;
        for (const auto& [base, size] : functions) {
            emit::Function fn;
            fn.base = base;
            fn.size = size;
            fn.name = shared.functions.at(base);
            for (std::uint32_t at = base; at < base + size; at += 4) fn.words.push_back(decode(at, word_at(test.code, at)));
            if (base + size + 4 <= test.code.size()) fn.word_after = word_at(test.code, base + size);
            const std::optional<std::string> body = emit::write_function(fn, shared);
            if (!body) {
                whole = false;
                break;
            }
            bodies += *body;
            written[test.name].insert(base);
        }
        if (!whole) {   // (a test of an instruction the translator does not write: left out, as a title's own recompile reports it)
            program.left_out.push_back(test.name);
            written.erase(test.name);
            continue;
        }
        program.files.push_back({test.name + ".cpp", text + bodies});
    }

    std::string out =
        "#define PPC_CONFIG_H_INCLUDED\n#include <ppc_context.h>\n#include <Windows.h>\n#include <cstdio>\n#include <format>\n\n"
        "#define PPC_CHECK_VALUE_U(f, lhs, rhs) if (lhs != rhs) std::puts(std::format(#f \" \" #lhs \" EXPECTED \" #rhs \" ACTUAL {:X}\", lhs).c_str())\n"
        "#define PPC_CHECK_VALUE_F(f, lhs, rhs) if (lhs != rhs) std::puts(std::format(#f \" \" #lhs \" EXPECTED \" #rhs \" ACTUAL {}\", lhs).c_str())\n\n";
    std::string calls;
    for (const Test& test : tests) {
        const auto addresses = written.find(test.name);
        if (addresses == written.end()) continue;
        std::map<std::string, std::string> symbols;   // the label -> its function
        for (const auto& [label, address] : labels_of(test.listing)) {
            if (addresses->second.contains(address)) symbols.emplace(label, std::format("{}_{:X}", test.name, address));
        }
        Lines in(test.source);
        while (in.next()) {
            if (in.str.empty() || in.str[0] == '#') continue;
            const std::size_t colon = in.str.find(':');
            if (colon == std::string::npos) continue;
            const std::string name = in.str.substr(0, colon);
            const auto symbol = symbols.find(name);
            if (symbol == symbols.end()) {
                program.log.push_back(std::format("{}: no function for {}", test.name, name));
                continue;
            }
            out += std::format("PPC_FUNC({});\n\nvoid {}(uint8_t* base) {{\n\tPPCContext ctx{{}};\n\tctx.fpscr.loadFromHost();\n", symbol->second, name);
            // the inputs: the comment lines right after the label
            while (in.next() && !in.str.empty() && in.str[0] == '#') {
                if (in.str.size() < 2 || in.str[1] != '_') continue;
                if (const std::size_t key = in.str.find("REGISTER_IN"); key != std::string::npos) {
                    const auto [reg, second] = register_of(in.str, key);
                    if (reg[0] == 'v') {
                        const std::vector<std::string> w = vector_words(in.str, second + 1);
                        for (int i = 0; i < 4; ++i) out += std::format("\tctx.{}.u32[{}] = 0x{};\n", reg, 3 - i, w[static_cast<std::size_t>(i)]);
                    } else {
                        out += std::format("\tctx.{}.{}64 = {};\n", reg, in.str.find('.', second) != std::string::npos ? 'f' : 'u', in.str.substr(second + 1));
                    }
                } else if (const std::size_t mem = in.str.find("MEMORY_IN"); mem != std::string::npos) {
                    const auto [address, bytes] = memory_of(in.str, mem);
                    for (std::size_t j = 0; j < bytes.size(); ++j) out += std::format("\tbase[0x{} + 0x{:X}] = 0x{};\n", address, j, bytes[j]);
                }
            }
            // the instructions, to the results' comment lines
            while (in.next() && (in.str.empty() || in.str[0] != '#')) {
            }
            out += std::format("\t{}(ctx, base);\n", symbol->second);
            do {
                if (in.str.size() < 2 || in.str[1] != '_') continue;
                if (const std::size_t key = in.str.find("REGISTER_OUT"); key != std::string::npos) {
                    const auto [reg, second] = register_of(in.str, key);
                    if (reg[0] == 'c') continue;   // (the condition register: not compared, as the test recompiler did not)
                    if (reg[0] == 'v') {
                        const std::vector<std::string> w = vector_words(in.str, second + 1);
                        for (int i = 0; i < 4; ++i)
                            out += std::format("\tPPC_CHECK_VALUE_U({}, ctx.{}.u32[{}], 0x{});\n", name, reg, 3 - i, w[static_cast<std::size_t>(i)]);
                    } else {
                        const bool fp = in.str.find('.', second) != std::string::npos;
                        out += std::format("\tPPC_CHECK_VALUE_{}({}, ctx.{}.{}64, {});\n", fp ? 'F' : 'U', name, reg, fp ? 'f' : 'u', in.str.substr(second + 1));
                    }
                } else if (const std::size_t mem = in.str.find("MEMORY_OUT"); mem != std::string::npos) {
                    const auto [address, bytes] = memory_of(in.str, mem);
                    for (std::size_t j = 0; j < bytes.size(); ++j)
                        out += std::format("\tPPC_CHECK_VALUE_U({}, base[0x{} + 0x{:X}], 0x{});\n", name, address, j, bytes[j]);
                }
            } while (in.next() && !in.str.empty() && in.str[0] == '#');
            out += "}\n\n";
            calls += std::format("\t{}(base);\n", name);
        }
    }
    out += "int main() {\n\tuint8_t* base = reinterpret_cast<uint8_t*>(VirtualAlloc(nullptr, 0x100000000ull, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));\n";
    out += calls;
    out += "\treturn 0;\n}\n";
    program.files.push_back({"main.cpp", std::move(out)});
    return program;
}

}  // namespace cb::recompile::ppc_tests
