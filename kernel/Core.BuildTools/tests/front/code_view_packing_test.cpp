// Debug information in linked programs (build/front/code_view_packing.hpp): what LINK 2.0 (32 bits) and LINK 5.60 (16 bits) leave in the same programs.
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "build/front/code_view_packing.hpp"
#include "build/own_compiler.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"

namespace {

namespace stdfs = std::filesystem;
using cb::build::tools::Bits;

std::uint32_t number(std::string_view bytes, std::size_t at, int size = 4) {
    std::uint32_t v = 0;
    for (int i = 0; i < size; ++i) v |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes.at(at + static_cast<std::size_t>(i)))) << (8 * i);
    return v;
}
int times(std::string_view in, std::string_view what) {
    int n = 0;
    for (std::size_t at = in.find(what); at != std::string_view::npos; at = in.find(what, at + 1)) ++n;
    return n;
}

struct Information {
    explicit Information(const std::string& program) {
        if (program.size() < 8 || program.compare(program.size() - 8, 4, "NB09") != 0) return;
        start = program.size() - number(program, program.size() - 4);
        all = program.substr(start);
    }
    // All parts of a kind.
    std::vector<std::string> parts(std::uint32_t kind) const {
        std::vector<std::string> out;
        if (all.empty()) return out;
        const std::size_t directory = number(all, 4);
        for (std::size_t i = 0; i < number(all, directory + 4); ++i) {
            const std::size_t entry = directory + 16 + 12 * i;
            if (number(all, entry, 2) == kind) out.push_back(all.substr(number(all, entry + 4), number(all, entry + 8)));
        }
        return out;
    }
    std::string part(std::uint32_t kind) const {
        const auto all_of_it = parts(kind);
        return all_of_it.size() == 1 ? all_of_it[0] : std::string();
    }
    std::string all;
    std::size_t start = 0;
};
constexpr std::uint32_t kSymbols = 0x125, kLines = 0x127, kGlobals = 0x129, kTypes = 0x12B, kFiles = 0x133, kStatics = 0x134;

struct Program {
    Program(std::string_view name, Bits bits, const std::vector<std::string>& link) : path(cb::testing::work_path("front-code-view-test") / name) {
        std::error_code error;
        stdfs::remove_all(path, error);
        stdfs::create_directories(path);
        const std::string node = "struct Node { struct Node *next; int v; };\n";
        cb::fs::write_text(path / "a.c", node + "int g; static struct Node first;\nstatic int inner(struct Node *n) { return n->v; }\nint f(int x)\n{\n    int y = x * 2;\n    first.v = y;\n    return inner(&first) + g;\n}\n");
        cb::fs::write_text(path / "b.c", node + "struct Node other; int _acrtused, f(int);\nint main(void) { other.v = 1; return f(other.v); }\n");
        cb::fs::write_text(path / "a.def", "LIBRARY a\nEXETYPE WINDOWS\n");   // (a library: it needs no beginning)
        const auto compiled = cb::build::tools::compile_c(bits, {"/c", "/nologo", "/Zl", "/Z7", "/Od", "/Gs", "a.c", "b.c"}, path);
        CB_CHECK_EQ(compiled.exit_code, 0);
        const auto linked = cb::build::tools::link_c(bits, link, path);
        CB_CHECK(linked.out.find("not packed") == std::string::npos);
        bytes = cb::fs::read_text(path / "a.exe");
    }
    stdfs::path path;
    std::string bytes;
};

}  // namespace

CB_TEST("front_code_view_packing.a_program_of_32_bits", [] {
    const Program p("pe", Bits::ThirtyTwo, {"/nologo", "/debug", "/entry:main", "/subsystem:console", "/out:a.exe", "a.obj", "b.obj"});
    const Information has(p.bytes);
    // each type once, though two objects have it
    const std::string types = has.part(kTypes);
    CB_CHECK_EQ(times(types, "\x04Node"), 1);
    CB_CHECK_EQ(times(types, "\x04next"), 1);
    const std::string globals = has.part(kGlobals), statics = has.part(kStatics);
    CB_CHECK_EQ(times(globals, "\x01g"), 1);
    CB_CHECK_EQ(times(globals, "\x05other"), 1);
    CB_CHECK_EQ(times(globals, std::string("\x0E\0\0\4", 4)), 2);       // f and main: where they are
    CB_CHECK_EQ(times(statics, std::string("\x0E\0\0\4", 4)), 1);       // inner
    CB_CHECK_EQ(times(statics, std::string("\x0E\0\1\4", 4)), 1);       // first
    CB_CHECK_EQ(has.parts(kSymbols).size(), 2u);
    // the lines are the source's: the file by its name, the numbers from its beginning
    const auto lines = has.parts(kLines);
    CB_CHECK_EQ(lines.size(), 2u);
    CB_CHECK_EQ(times(has.part(kFiles), "\x03" "a.c"), 1);
    std::string numbers;
    for (const std::string& l : lines) {
        if (l.find("\x03" "a.c") == std::string::npos) continue;
        const std::size_t table = number(l, number(l, 4) + 4), count = number(l, table + 2, 2);
        for (std::size_t i = 0; i < count; ++i) numbers += std::to_string(number(l, table + 4 + 4 * count + 2 * i, 2)) + " ";
    }
    CB_CHECK(numbers.starts_with("3 5 6 7 8 "));   // (whether the last brace has a line of its own is the compiler's)
    // the program's header says where the information is and how long
    const std::size_t header = number(p.bytes, 0x3C);
    CB_CHECK(number(p.bytes, header + 24 + 96 + 6 * 8) != 0);
    std::string entry;
    for (const std::size_t n : {p.bytes.size() - has.start, std::size_t{0}, has.start})
        if (n != 0)
            for (int i = 0; i < 4; ++i) entry += static_cast<char>(n >> 8 * i);
    const std::size_t at = p.bytes.find(entry.substr(4));
    CB_CHECK(at != std::string::npos && at >= 8 && p.bytes.compare(at - 8, 4, entry.substr(0, 4)) == 0);
});

CB_TEST("front_code_view_packing.a_program_of_16_bits", [] {
    const Program p("ne", Bits::Sixteen, {"/NOLOGO", "/CO", "/NOI", "/NOD", "a+b,a.exe,nul,,a;"});
    const Information has(p.bytes);
    CB_CHECK_EQ(times(has.part(kTypes), "\x04Node"), 1);
    CB_CHECK_EQ(times(has.part(kGlobals), "\x05other"), 1);
    CB_CHECK_EQ(times(has.part(kStatics), std::string("\x0E\0\0\4", 4)), 1);
    CB_CHECK_EQ(times(has.part(kFiles), "\x03" "a.c"), 1);
    // without the switch there is none
    CB_CHECK(Information(Program("ne-plain", Bits::Sixteen, {"/NOLOGO", "/NOI", "/NOD", "a+b,a.exe,nul,,a;"}).bytes).all.empty());
});

CB_TEST("front_code_view_packing.what_is_not_whole_stays", [] {
    const Program p("cut", Bits::ThirtyTwo, {"/nologo", "/debug", "/entry:main", "/subsystem:console", "/out:a.exe", "a.obj", "b.obj"});
    std::vector<std::uint8_t> program(p.bytes.begin(), p.bytes.end());
    const auto packed = program;
    CB_CHECK_EQ(cb::build::front::pack_code_view(program), std::string());       // (it is packed)
    CB_CHECK(program == packed);
    program = {'N', 'B', '0', '5', 0, 0, 0, 0, 'N', 'B', '0', '5', 0xFF, 0, 0, 0};
    const auto broken = program;
    CB_CHECK(!cb::build::front::pack_code_view(program).empty());
    program = broken;
    program[12] = 16;
    CB_CHECK(!cb::build::front::pack_code_view(program).empty());
    CB_CHECK_EQ(program.size(), broken.size());
});
