// The C++ of a program in its build with Microsoft's tools (microsoft_cpp.cpp): which function of the source is which of the original's, what is
// left out when the compiler refuses it, and whose code is taken.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "build/microsoft_cpp.hpp"
#include "core/testing.hpp"
#include "formats/pe.hpp"

namespace {

namespace microsoft = cb::build::module::microsoft;

void put(cb::Bytes& b, std::uint32_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) b.push_back(static_cast<std::uint8_t>(v >> 8 * i));
}

// A function of an object: its name, its code and the fields {offset, symbol} the linker fills in.
struct Piece {
    std::string symbol;
    cb::Bytes code;
    std::vector<std::pair<std::uint32_t, std::string>> fields;
};

// A COFF object with a code section for each of the functions.
cb::Bytes object_of(const std::vector<Piece>& pieces) {
    constexpr std::uint32_t kHeader = 20, kSection = 40, kRelocation = 10;
    const auto count = static_cast<std::uint32_t>(pieces.size());
    std::vector<std::string> names;   // (the functions, then what their fields are of)
    for (const Piece& p : pieces) names.push_back(p.symbol);
    std::uint32_t symbols = kHeader + kSection * count;
    for (const Piece& p : pieces) {
        symbols += static_cast<std::uint32_t>(p.code.size()) + kRelocation * static_cast<std::uint32_t>(p.fields.size());
        for (const auto& [at, name] : p.fields)
            if (std::ranges::find(names, name) == names.end()) names.push_back(name);
    }
    cb::Bytes b;
    put(b, 0x14C, 2), put(b, count, 2), put(b, 0, 4), put(b, symbols, 4), put(b, static_cast<std::uint32_t>(names.size()), 4), put(b, 0, 4);
    std::uint32_t at_code = kHeader + kSection * count;
    for (const Piece& p : pieces) {
        const auto size = static_cast<std::uint32_t>(p.code.size()), fields = static_cast<std::uint32_t>(p.fields.size());
        for (const char c : std::string_view(".text\0\0\0", 8)) b.push_back(static_cast<std::uint8_t>(c));
        put(b, 0, 8), put(b, size, 4), put(b, at_code, 4), put(b, at_code + size, 4), put(b, 0, 4), put(b, fields, 2), put(b, 0, 2), put(b, 0x60000020, 4);
        at_code += size + kRelocation * fields;
    }
    for (const Piece& p : pieces) {
        b.insert(b.end(), p.code.begin(), p.code.end());
        for (const auto& [at, name] : p.fields) {
            const bool relative = at > 0 && (p.code[at - 1] == 0xE8 || p.code[at - 1] == 0xE9);   // (a call's or a jump's)
            put(b, at, 4), put(b, static_cast<std::uint32_t>(std::ranges::find(names, name) - names.begin()), 4), put(b, relative ? 20 : 6, 2);
        }
    }
    std::string text;
    for (std::size_t i = 0; i < names.size(); ++i) {
        const bool function = i < pieces.size();
        put(b, 0, 4), put(b, static_cast<std::uint32_t>(4 + text.size()), 4), put(b, 0, 4);
        put(b, function ? static_cast<std::uint32_t>(i + 1) : 0, 2), put(b, function ? 0x20 : 0, 2), put(b, 2, 1), put(b, 0, 1);
        text += names[i] + '\0';
    }
    put(b, static_cast<std::uint32_t>(4 + text.size()), 4);
    b.insert(b.end(), text.begin(), text.end());
    return b;
}
cb::Bytes object_of(const std::string& symbol, const cb::Bytes& code, const std::vector<std::pair<std::uint32_t, std::string>>& fields) {
    return object_of({Piece{symbol, code, fields}});
}

// A 32-bit program at 0x400000 with this code at 0x401000 and nothing else.
cb::formats::pe::Image program_of(const cb::Bytes& code) {
    constexpr std::uint32_t kPe = 0x40, kOptional = 0xE0, kFile = 0x200;
    cb::Bytes b = {'M', 'Z'};
    b.resize(0x3C), put(b, kPe, 4);
    for (const char c : std::string_view("PE\0\0", 4)) b.push_back(static_cast<std::uint8_t>(c));
    put(b, 0x14C, 2), put(b, 1, 2), b.resize(b.size() + 12), put(b, kOptional, 2), put(b, 0x102, 2);
    const std::size_t optional = b.size();
    b.resize(optional + kOptional);
    const auto set = [&](std::size_t at, std::uint32_t v) {
        for (std::size_t i = 0; i < 4; ++i) b[optional + at + i] = static_cast<std::uint8_t>(v >> 8 * i);
    };
    set(0, 0x10B), set(4, kFile), set(16, 0x1000), set(20, 0x1000), set(28, 0x400000), set(32, 0x1000), set(36, kFile), set(40, 4), set(48, 4);
    set(56, 0x2000), set(60, kFile), set(68, 2), set(92, 16);
    for (const char c : std::string_view(".text\0\0\0", 8)) b.push_back(static_cast<std::uint8_t>(c));
    put(b, kFile, 4), put(b, 0x1000, 4), put(b, kFile, 4), put(b, kFile, 4), b.resize(b.size() + 12), put(b, 0x60000020, 4);
    b.resize(kFile);
    b.insert(b.end(), code.begin(), code.end());
    b.resize(2 * kFile);
    return cb::formats::pe::Image::parse(std::move(b));
}

}  // namespace

CB_TEST("build.microsoft_cpp.the_source_says_where_its_functions_are", [] {
    const auto places = microsoft::places_of_functions("#include \"m.h\"\n"
                                                       "CDialog::CDialog(int a1) : CWnd() {\n    // at 0x44da36\n}\n\n"
                                                       "CDialog::~CDialog() {\n    // at 0x44dae3\n}\n\n"
                                                       "s_point *Outer::Inner::sub_001740(int a1) {\n    // at 0x401740\n}\n\n"
                                                       "int sub_005A40(int a1) {\n    return a1;\n}\n\n"
                                                       "void no_place() {\n}\n",
                                                       0x400000);
    const std::map<std::string, std::set<std::uint64_t>> expected = {{"??0CDialog@@", {0x4DA36}},
                                                                     {"??1CDialog@@", {0x4DAE3}},
                                                                     {"?sub_001740@Inner@Outer@@", {0x1740}},
                                                                     {"_sub_005A40", {0x5A40}},
                                                                     {"?sub_005A40@@", {0x5A40}}};
    CB_CHECK(places == expected);
    CB_CHECK_EQ(microsoft::name_without_types("??0CDialog@@QAE@H@Z"), std::string("??0CDialog@@"));
    CB_CHECK_EQ(microsoft::name_without_types("?sub_001740@Inner@Outer@@QAEPAUs_point@@H@Z"), std::string("?sub_001740@Inner@Outer@@"));
    CB_CHECK_EQ(microsoft::name_without_types("_sub_005A40"), std::string("_sub_005A40"));
    CB_CHECK_EQ(microsoft::name_without_types("_sub_005A40@4"), std::string("_sub_005A40"));
});

CB_TEST("build.microsoft_cpp.a_function_the_compiler_refuses_is_left_out", [] {
    std::vector<std::string> lines = {"int a() {", "    return b;", "}", "", "int c() {", "    return 1;", "}"};
    CB_CHECK_EQ(microsoft::without_refused(lines, "m.cpp", "m.cpp\r\nm.cpp(2) : error C2065: 'b' : undeclared identifier\r\nm.cpp(6) : warning C4035: x\r\n"), std::size_t{1});
    CB_CHECK(lines == std::vector<std::string>({"", "", "", "", "int c() {", "    return 1;", "}"}));
    CB_CHECK_EQ(microsoft::without_refused(lines, "m.cpp", "m.h(6) : error C2146: syntax error\r\n"), std::size_t{0});   // (a header's: no function's)
    CB_CHECK_EQ(microsoft::without_refused(lines, "m.cpp", "m.cpp(4) : error C2146: syntax error\r\n"), std::size_t{0});   // (between functions)
});

CB_TEST("build.microsoft_cpp.an_object_the_compiler_refuses_is_left_out", [] {
    std::vector<std::string> lines = {"// made before main, at 0x401000", "Class_A data_403000(b);", "", "int c() {", "    return 1;", "}"};
    const std::string said = "m.cpp(2) : error C2065: 'b' : undeclared identifier\r\nm.cpp(2) : error C2664: x\r\n";
    CB_CHECK_EQ(microsoft::without_refused(lines, "m.cpp", said), std::size_t{1});
    CB_CHECK(lines == std::vector<std::string>({"// made before main, at 0x401000", "", "", "int c() {", "    return 1;", "}"}));
});

CB_TEST("build.microsoft_cpp.what_makes_the_objects_is_found_by_its_code", [] {
    CB_CHECK(microsoft::starts_before_main("// made before main, at 0x401000\nA data_403008(5);\n// at 0x401020\n", 0x400000) == std::set<std::uint64_t>({0x1000}));
    // 401000: jmp 401010      401010: push 5 / mov ecx, 403008 / call 401030 / ret
    cb::Bytes code = {0xE9, 0x0B, 0, 0, 0};
    code.resize(0x10, 0xCC);
    for (const int v : {0x6A, 0x05, 0xB9, 0x08, 0x30, 0x40, 0x00, 0xE8, 0x14, 0, 0, 0, 0xC3}) code.push_back(static_cast<std::uint8_t>(v));
    code.resize(0x30, 0xCC);
    code.push_back(0xC3);
    const cb::formats::pe::Image original = program_of(code);
    const auto found = [&](const std::string& object, std::uint8_t argument) {
        const cb::Bytes made = {0x6A, argument, 0xB9, 0, 0, 0, 0, 0xE8, 0, 0, 0, 0, 0xC3};
        const cb::Bytes both = object_of({Piece{"_$E2", {0xE9, 0, 0, 0, 0}, {{1, "_$E1"}}}, Piece{"_$E1", made, {{3, object}, {8, "??0A@@QAE@H@Z"}}}});
        std::map<std::uint64_t, std::string> out;
        for (const auto& [rva, f] : microsoft::functions_of_objects(both, {0x1000}, original)) out[rva] = f.symbol;
        return out;
    };
    CB_CHECK(found("_data_403008", 5) == (std::map<std::uint64_t, std::string>{{0x1000, "_$E2"}, {0x1010, "_$E1"}}));
    CB_CHECK(found("_data_40300c", 5).empty());   // (another object's)
    CB_CHECK(found("_data_403008", 6).empty());   // (other code: and what hands on to it has no place either)
});

CB_TEST("build.microsoft_cpp.a_function_that_names_another_address_is_not_the_originals", [] {
    // 401000: mov eax, [403008] / call 401010 / ret      401010: ret
    cb::Bytes code = {0xA1, 0x08, 0x30, 0x40, 0x00, 0xE8, 0x06, 0, 0, 0, 0xC3};
    code.resize(0x10, 0xCC);
    code.push_back(0xC3);
    const cb::formats::pe::Image original = program_of(code);
    const std::map<std::string, std::set<std::uint64_t>> places = {{"_sub_001000", {0x1000}}};
    const std::map<std::string, std::set<std::uint64_t>> all = {{"_sub_001000", {0x1000}}, {"?f@A@@", {0x1010, 0x1020}}, {"?g@A@@", {0x1020}}};
    const auto taken = [&](const std::string& variable, std::uint8_t added, const std::string& called) {
        const cb::Bytes made = {0xA1, added, 0, 0, 0, 0xE8, 0, 0, 0, 0, 0xC3};
        return microsoft::functions_with_the_originals_code(object_of("_sub_001000", made, {{1, variable}, {6, called}}), places, all, original).contains(0x1000);
    };
    CB_CHECK(taken("_g403008", 0, "_sub_001010"));
    CB_CHECK(taken("_data_403000", 8, "_sub_001010@4"));   // (eight bytes into it)
    CB_CHECK(!taken("_g40300c", 0, "_sub_001010"));
    CB_CHECK(!taken("_g403008", 0, "_sub_001020"));
    CB_CHECK(taken("_g403008", 0, "?f@A@@QAEXXZ"));        // (one of two of that name)
    CB_CHECK(!taken("_g403008", 0, "?g@A@@QAEXXZ"));
    CB_CHECK(taken("_gadget", 0, "_strlen"));              // (names that say nothing of an address)
});

CB_TEST("build.microsoft_cpp.the_code_is_the_cpps_and_its_addresses_are_the_builds", [] {
    // push ebp / mov eax, [g] / call f / mov fs:[0], eax / ret
    const cb::Bytes code = {0x55, 0xA1, 0, 0, 0, 0, 0xE8, 0, 0, 0, 0, 0x64, 0xA3, 0, 0, 0, 0, 0xC3};
    cb::Bytes kept = code;
    kept[2] = 8;   // (the variable is eight bytes into the build's)
    kept.insert(kept.end(), {0xCC, 0xCC});
    const cb::Bytes instructions = object_of("_sub_001000", kept, {{2, "_codebreaker_data_1"}, {7, "_sub_002000"}});
    microsoft::CppFunction f{"?sub_001000@A@@QAEXXZ", "A.cpp", code, {{2, "_g403008"}, {7, "?sub_002000@A@@QAEXXZ"}, {13, "__except_list"}}};
    CB_CHECK(microsoft::object_of_cpp(instructions, f) == instructions);   // (the same bytes: that is what makes it the program's function)
    f.fields[13] = "_something";
    CB_CHECK(microsoft::object_of_cpp(instructions, f).empty());   // (an address where the original has a number)
    f.fields.erase(13);
    f.fields.erase(7);
    CB_CHECK(microsoft::object_of_cpp(instructions, f).empty());   // (a number where the original has an address)
    f.fields = {{2, "_g403008"}, {7, "?sub_002000@A@@QAEXXZ"}};
    f.code.pop_back();
    CB_CHECK(microsoft::object_of_cpp(instructions, f).empty());   // (the piece goes on)
});
