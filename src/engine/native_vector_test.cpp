// Tests of the processor instructions a native program's code reaches and the C++17 back end writes as <immintrin.h> intrinsics (translate/backends/cpp17_tree/native_vector).
//
// The operands of an instruction as the decompiler's description gives them -- `psllw(dest, count)`, `pshuflw(dest, src, imm)`, `vpaddb_avx2(src1, src2)` -- are checked against the
// emulator's implementation of the same instruction (emulate/cpu/pcode_ops_x86, itself held to Unicorn's by the emulator's tests): each definition the writer puts into a program is compiled
// with Visual C++ in one probe program, called on random registers, and its result is compared with the emulator's, byte for byte. A wrong operand order, a wrong lane width, a wrong
// immediate is a different result.
//
// It needs Visual C++ (vcvarsall.bat); a machine without it skips.
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <iostream>
#include <map>
#include <random>
#include <set>
#include <sstream>

#include "core/fs.hpp"
#include "core/tools.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "emulate/cpu/pcode_ops_x86.hpp"
#include "translate/backends/cpp17_tree/native_vector.hpp"

using namespace cb;
namespace stdfs = std::filesystem;
namespace vec = cb::translate::cpp17tree::native::vec;

namespace {

// Visual Studio's vcvarsall.bat (beside the vcvars64.bat the locator finds): empty where there is no Visual Studio.
stdfs::path vcvarsall() {
    const auto vcvars64 = tools::vcvars64();
    return vcvars64 ? vcvars64->parent_path() / "vcvarsall.bat" : stdfs::path();
}

std::string hex_of(const std::vector<std::uint8_t>& bytes) {
    std::string out;
    for (const std::uint8_t b : bytes) out += std::format("{:02x}", b);
    return out;
}

// The immediates each instruction is tried with (the ones that mean something to it).
std::vector<int> immediates(const std::string& name) {
    const auto has = [&](const char* part) { return name.find(part) != std::string::npos; };
    if (has("round")) return {0, 1, 2, 3, 9, 10, 11};
    if (has("cmp")) return {0, 1, 2, 3, 4, 5, 6, 7};
    if (has("palignr")) return {0, 3, 8, 16};
    if (has("pslldq") || has("psrldq")) return {0, 3, 8, 15, 16};
    if (has("blend")) return {0x5, 0xaa, 0xf, 0x3c};
    return {0x1b, 0xe4, 0x00, 0xa5};
}

struct Case {
    std::string name;
    int width = 16;
    int arity = 2;
    int imm = -1;
    std::vector<std::vector<std::uint8_t>> in;   // the vector operands
};

}  // namespace

CB_TEST("engine.native_vector.each_instruction_does_what_the_emulator_does", [] {
    CB_WINDOWS_ONLY("it runs Visual C++ and the probe program");
    cb::testing::require(vcvarsall(), "Visual C++");
    const auto& table = emulate::pcode_ops_x86::table();
    std::mt19937_64 rng(20261129);
    std::vector<Case> cases;
    std::string calls;
    std::string definitions;
    std::set<std::string> skipped;
    for (const std::string& name : vec::names()) {
        const vec::Op* op = vec::find(name);
        if (name.find("rcp") != std::string::npos || name.find("rsqrt") != std::string::npos) {   // (estimates: the processors differ in the low bits, the manual gives no value)
            skipped.insert(name);
            continue;
        }
        if (op->arities.empty() || table.find(name) == nullptr) {
            skipped.insert(name);   // (not a vector operation, or the emulator has no such operation: what it does stays unproven)
            continue;
        }
        definitions += op->text;
        for (const int width : op->widths)
            for (const int arity : op->arities)
                for (const int imm : op->imm ? immediates(name) : std::vector<int>{-1})
                    for (int k = 0; k < 4; ++k) {
                        Case c;
                        c.name = name;
                        c.width = width;
                        c.arity = arity;
                        c.imm = imm;
                        const bool shift = (name.find("psl") != std::string::npos || name.find("psr") != std::string::npos) && name.find("pshuf") == std::string::npos && !op->imm && arity == 2;
                        for (int a = 0; a < arity; ++a) {
                            std::vector<std::uint8_t> bytes(static_cast<std::size_t>(shift && a == 1 ? 16 : width));
                            for (auto& b : bytes) b = static_cast<std::uint8_t>(rng());
                            if (k == 0) for (std::size_t i = 0; i < bytes.size(); i += 4) { bytes[i] = 0; bytes[i + 1] &= 0x3f; }   // (small and mostly zero: counts, masks)
                            c.in.push_back(std::move(bytes));
                        }
                        // (the count of a shift: its low word holds a number, now and again a small one)
                        if (shift) { for (std::size_t i = 1; i < 8; ++i) c.in[1][i] = 0; c.in[1][0] = static_cast<std::uint8_t>(k * 5 + 1); }   // (the count is the lower quadword; the upper one is random: the processor ignores it)
                        cases.push_back(std::move(c));
                    }
    }
    CB_CHECK(cases.size() > 500);
    std::string source = "#include <cstddef>\n#include <cstdint>\n#include <cstdio>\n#include <cstring>\n#include <type_traits>\n";
    source += vec::support() + definitions;
    source += "template <std::size_t N> cb_bytes<N> H(const char* hex) { cb_bytes<N> r; for (std::size_t i = 0; i < N; ++i) { unsigned v; std::sscanf(hex + 2 * i, \"%2x\", &v); r.b[i] = static_cast<std::uint8_t>(v); } return r; }\n";
    source += "template <std::size_t N> void P(int index, const cb_bytes<N>& v) { std::printf(\"%d \", index); for (std::size_t i = 0; i < N; ++i) std::printf(\"%02x\", v.b[i]); std::printf(\"\\n\"); }\n";
    source += "int main() {\n";
    for (std::size_t i = 0; i < cases.size(); ++i) {
        const Case& c = cases[i];
        std::string args;
        for (std::size_t a = 0; a < c.in.size(); ++a) args += (a ? ", " : "") + std::format("H<{}>(\"{}\")", c.in[a].size(), hex_of(c.in[a]));
        source += std::format("    P({}, {}{}({}));\n", i, c.name, c.imm >= 0 ? std::format("<{}>", c.imm) : std::string(), args);
    }
    source += "}\n";
    fs::ScopedTempDir dir("cb-native-vector");
    const stdfs::path cpp = dir.path() / "probe.cpp", exe = dir.path() / "probe.exe", out = dir.path() / "out.txt";
    fs::write_text(cpp, source);
    const std::string command = std::string("cmd /c \"\"") + fs::to_text(vcvarsall()) + "\" x64 >nul 2>&1 && cl /nologo /std:c++17 /EHsc /MD /w /Od /Fe:\"" + fs::to_text(exe) + "\" /Fo:\"" + fs::to_text(dir.path()) +
                                "\\\\\" \"" + fs::to_text(cpp) + "\" > \"" + fs::to_text(dir.path() / "cl.log") + "\" 2>&1\"";
    std::system(command.c_str());
    if (!stdfs::exists(exe)) std::cout << fs::read_text(dir.path() / "cl.log") << "\n";
    CB_CHECK(stdfs::exists(exe));
    if (!stdfs::exists(exe)) return;
    std::system(("\"\"" + fs::to_text(exe) + "\" > \"" + fs::to_text(out) + "\" 2>&1\"").c_str());
    std::map<std::size_t, std::string> got;
    const std::string printed = fs::read_text(out);
    for (const std::string_view line : text::lines(printed)) {
        const std::size_t space = line.find(' ');
        if (space == std::string_view::npos) continue;
        got[static_cast<std::size_t>(std::stoul(std::string(line.substr(0, space))))] = std::string(text::trim(line.substr(space + 1)));
    }
    CB_CHECK_EQ(got.size(), cases.size());
    alignas(16) static unsigned char storage[8192];   // (the handlers of these operations read no state of the emulator: MXCSR is not bound)
    auto& emulator = *reinterpret_cast<emulate::pcode_ops::Emu*>(storage);
    emulate::pcode_ops_x86::Context context;
    std::size_t compared = 0, refused = 0;
    std::set<std::string> wrong, unrunnable;
    for (std::size_t i = 0; i < cases.size(); ++i) {
        const Case& c = cases[i];
        emulate::pcode_ops::Call call;
        std::uint8_t imm = static_cast<std::uint8_t>(c.imm);
        for (std::size_t a = 0; a < c.in.size(); ++a) {
            call.in[call.nIn] = c.in[a].data();
            call.inSize[call.nIn] = static_cast<unsigned>(c.in[a].size());
            ++call.nIn;
        }
        if (c.imm >= 0) {
            call.in[call.nIn] = &imm;
            call.inSize[call.nIn] = 1;
            ++call.nIn;
        }
        std::vector<std::uint8_t> result(static_cast<std::size_t>(c.width), 0);
        call.out = result.data();
        call.outSize = static_cast<unsigned>(c.width);
        if (!(*table.find(c.name))(emulator, call, &context)) {
            ++refused;
            unrunnable.insert(c.name + "/" + std::to_string(c.arity));
            continue;
        }
        ++compared;
        if (hex_of(result) != got[i]) wrong.insert(std::format("{}/{} imm {} width {}: wanted {} got {}", c.name, c.arity, c.imm, c.width, hex_of(result), got[i]));
    }
    std::cout << std::format("native_vector: {} instructions written, {} calls compared with the emulator, {} the emulator has no form for, {} differ\n", definitions.empty() ? 0 : vec::names().size() - skipped.size(),
                             compared, refused, wrong.size());
    for (const std::string& w : wrong) std::cout << "  DIFFERS " << w.substr(0, 400) << "\n";
    for (const std::string& u : unrunnable) std::cout << "  not comparable " << u << "\n";
    CB_CHECK(wrong.empty());
    CB_CHECK(compared > 500);
});

// The x87's extended numbers (the engine's `unkuint10`, written `cb_bytes<10>`): a double converted to one has the layout of the format (sign, 15 bits of exponent biased 16383, 64 bits of
// mantissa with the integer bit), and one converted back is the double.
CB_TEST("engine.native_vector.an_extended_number_is_the_x87s", [] {
    CB_WINDOWS_ONLY("it runs Visual C++ and the probe program");
    cb::testing::require(vcvarsall(), "Visual C++");
    const std::vector<double> values = {0.0, 1.0, -2.5, 3.141592653589793, 1e300, -1e-300, 5e-324, 1e-310, 123456789.125, 0.1};
    std::string source = "#include <cstddef>\n#include <cstdint>\n#include <cstdio>\n#include <cstring>\n#include <type_traits>\n" + vec::support();
    source += "int main() {\n    const unsigned long long bits[] = {";
    for (const double v : values) {
        std::uint64_t b;
        std::memcpy(&b, &v, 8);
        source += std::format("0x{:x}ull, ", b);
    }
    source += "};\n    for (unsigned long long b : bits) { double v; std::memcpy(&v, &b, 8); cb_bytes<10> x(v); for (int i = 0; i < 10; ++i) std::printf(\"%02x\", x.b[i]); double back = x; unsigned long long r; std::memcpy(&r, &back, 8); std::printf(\" %016llx\\n\", r); }\n}\n";
    fs::ScopedTempDir dir("cb-native-vector-x87");
    const stdfs::path cpp = dir.path() / "probe.cpp", exe = dir.path() / "probe.exe", out = dir.path() / "out.txt";
    fs::write_text(cpp, source);
    const std::string command = std::string("cmd /c \"\"") + fs::to_text(vcvarsall()) + "\" x64 >nul 2>&1 && cl /nologo /std:c++17 /EHsc /MD /w /Od /Fe:\"" + fs::to_text(exe) + "\" /Fo:\"" + fs::to_text(dir.path()) +
                                "\\\\\" \"" + fs::to_text(cpp) + "\" > \"" + fs::to_text(dir.path() / "cl.log") + "\" 2>&1\"";
    std::system(command.c_str());
    CB_CHECK(stdfs::exists(exe));
    if (!stdfs::exists(exe)) return;
    std::system(("\"\"" + fs::to_text(exe) + "\" > \"" + fs::to_text(out) + "\" 2>&1\"").c_str());
    const std::string printed = fs::read_text(out);
    std::size_t i = 0;
    for (const std::string_view line : text::lines(printed)) {
        if (i >= values.size()) break;
        const double v = values[i++];
        std::string want(20, '0');
        if (v != 0.0) {
            int e = 0;
            const double f = std::frexp(std::fabs(v), &e);   // (f in [0.5, 1): the mantissa with its integer bit is f * 2^64)
            const std::uint64_t mantissa = static_cast<std::uint64_t>(std::ldexp(f, 64));
            const unsigned top = static_cast<unsigned>(e - 1 + 16383) | (v < 0 ? 0x8000u : 0u);
            want.clear();
            for (int k = 0; k < 8; ++k) want += std::format("{:02x}", static_cast<unsigned>((mantissa >> (8 * k)) & 0xff));
            want += std::format("{:02x}{:02x}", top & 0xff, top >> 8);
        }
        CB_CHECK_EQ(std::string(line.substr(0, 20)), want);
        std::uint64_t bits;
        std::memcpy(&bits, &v, 8);
        CB_CHECK_EQ(std::string(text::trim(line.substr(21))), std::format("{:016x}", bits));
    }
    CB_CHECK_EQ(i, values.size());
});
