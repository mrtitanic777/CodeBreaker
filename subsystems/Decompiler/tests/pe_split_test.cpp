// Tests of a 32-bit program's functions as source files (pe_split.hpp).
#include "decompile/pe_split.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "core/testing.hpp"

namespace cb::decompile::pe_split {
namespace {

Function pst_function(Va start, std::vector<std::size_t> calls, std::vector<Va> data) {
    return {start, "sub_" + std::to_string(start), "int sub_" + std::to_string(start) + "() { return 0; }", std::move(calls), std::move(data), false};
}

// Two files of three functions: each calls and shares data among its own.
std::vector<Function> pst_two_files() {
    return {pst_function(0x1000, {1, 2}, {0x9000}), pst_function(0x1010, {2}, {0x9000, 0x9004}), pst_function(0x1020, {}, {0x9004}),
            pst_function(0x1030, {4, 5}, {0x9100}), pst_function(0x1040, {5}, {0x9100, 0x9104}), pst_function(0x1050, {}, {0x9104})};
}

CB_TEST("decompile.pe_split.boundary_between_two_files", [] {
    const std::vector<Function> f = pst_two_files();
    CB_CHECK(boundaries(f) == std::vector<std::size_t>{3});
});

CB_TEST("decompile.pe_split.no_debug_information_is_a_best_guess", [] {
    const std::vector<Function> f = pst_two_files();
    const Split s = plan(f, {}, {}, "t");
    CB_CHECK_EQ(s.units.size(), std::size_t{2});
    CB_CHECK_EQ(s.units[0].file, std::string("t_part01.c"));
    CB_CHECK(s.units[0].tier == Tier::BestGuess);
});

CB_TEST("decompile.pe_split.debug_information_is_proven", [] {
    const std::vector<Function> f = pst_two_files();
    const std::vector<Module> modules = {{"src\\ALPHA.obj", {{0x1000, 0x30}}}, {"beta.obj", {{0x1030, 0x30}}}};
    const Split s = plan(f, modules, {}, "t");
    CB_CHECK_EQ(s.units.size(), std::size_t{2});
    CB_CHECK_EQ(s.units[0].file, std::string("alpha.c"));
    CB_CHECK_EQ(s.units[1].file, std::string("beta.c"));
    CB_CHECK(s.units[0].tier == Tier::Proven && s.units[1].tier == Tier::Proven);
});

CB_TEST("decompile.pe_split.library_code_is_the_runtime_file", [] {
    std::vector<Function> f = pst_two_files();
    f[5].stub = true;
    const std::vector<Module> modules = {{"prog.obj", {{0x1000, 0x20}}}, {"heap\\obj\\i386\\free.obj", {{0x1020, 0x10}}}};
    const Split s = plan(f, modules, {0x1040}, "t");
    bool found = false;
    for (const Unit& u : s.units)
        if (u.file == "t_runtime.c") found = u.tier == Tier::Runtime && u.functions == std::vector<std::size_t>{2, 4, 5};
    CB_CHECK(found);
    // one with its import's own name calls itself for ever, and is left out
    f[5].name = "SpoolerInit";
    f[5].text = "int4 __cdecl SpoolerInit(void)\n\n{\n  int4 iVar1;\n  \n  iVar1 = SpoolerInit();\n  return iVar1;\n}\n";
    for (const Unit& u : plan(f, modules, {0x1040}, "t").units) CB_CHECK(std::ranges::find(u.functions, std::size_t{5}) == u.functions.end());
    f[5].text = "int4 __cdecl SpoolerInit(void)\n\n{\n  return pSpoolerInit();\n}\n";
    CB_CHECK(std::ranges::any_of(plan(f, modules, {0x1040}, "t").units, [](const Unit& u) { return std::ranges::find(u.functions, std::size_t{5}) != u.functions.end(); }));
    CB_CHECK(runtime_module("startup\\obj\\i386\\crt0.obj") && runtime_module("KERNEL32.dll") && !runtime_module("worker.obj"));
    CB_CHECK(runtime_module("adj_fdiv.obj"));   // (the library's way round the Pentium's division fault, written in assembly: CALC and OLEAUT32 of Windows NT 4)
});

CB_TEST("decompile.pe_split.a_file_that_was_assembly_is_a_unit_of_its_own", [] {
    const std::vector<Function> f = pst_two_files();
    const std::vector<Module> files{{"..\\i386\\Trap.asm", {{0x1010, 0x20}}}, {"chkstk.asm", {{0x1040, 0x20}}}};
    const std::vector<Module> objects{{"obj\\i386\\trap.obj", {{0x1010, 0x20}}}, {"main.obj", {{0x1000, 0x10}, {0x1030, 0x10}}}};
    const Split s = plan(f, objects, {0x1050}, "t", files);   // (of chkstk.asm, one function is the library's: the file is)
    const auto unit = std::ranges::find(s.units, Tier::Assembly, &Unit::tier);
    CB_CHECK(unit != s.units.end());
    CB_CHECK_EQ(unit->file, std::string("trap.asm"));
    CB_CHECK(unit->functions == (std::vector<std::size_t>{1, 2}));
    CB_CHECK_EQ(std::ranges::count(s.units, Tier::Assembly, &Unit::tier), 1);
    for (const Unit& u : s.units)
        if (u.tier != Tier::Assembly) CB_CHECK(std::ranges::find(u.functions, 1U) == u.functions.end());
});

CB_TEST("decompile.pe_split.a_classes_virtual_functions_are_its_own_file", [] {
    std::vector<Function> f = pst_two_files();
    f[1].name = "Widget__vf_0";
    f[4].name = "Widget__vf_2";
    f[5].name = "Outer__Inner__vf_1";
    f[2].name = "sub__vf_x";   // (not a slot number: no class)
    const Split s = plan(f, {}, {}, "t");
    CB_CHECK(s.units.size() >= 3);
    CB_CHECK_EQ(s.units[0].file, std::string("Widget.c"));
    CB_CHECK(s.units[0].tier == Tier::Class && s.units[0].functions == std::vector<std::size_t>{1, 4});
    CB_CHECK_EQ(s.units[1].file, std::string("Outer__Inner.c"));
    CB_CHECK(s.units[1].functions == std::vector<std::size_t>{5});
    for (std::size_t k = 2; k < s.units.size(); ++k) CB_CHECK(s.units[k].tier == Tier::BestGuess);
    // debug information comes first: a class's function in a named object stays in that object's file
    const std::vector<Module> modules = {{"widget.obj", {{0x1010, 0x10}}}};
    const Split proven = plan(f, modules, {}, "t");
    CB_CHECK_EQ(proven.units[0].file, std::string("widget.c"));
    CB_CHECK(proven.units[1].file == "Widget.c" && proven.units[1].functions == std::vector<std::size_t>{4});
    const auto files = source_files("t", "/* t */\n", s, f);
    CB_CHECK(files.back().second.find("class       Widget.c") != std::string::npos);
});

CB_TEST("decompile.pe_split.every_function_is_written_once", [] {
    const std::vector<Function> f = pst_two_files();
    const auto files = source_files("t", "/* t */\n\nint x;\n", plan(f, {}, {}, "t"), f);
    CB_CHECK_EQ(files.front().first, std::string("t.h"));
    CB_CHECK_EQ(files.back().first, std::string("SOURCE_FILES.txt"));
    CB_CHECK(files.back().second.find("best guess") != std::string::npos);
    for (const Function& g : f) {
        int seen = 0;
        for (std::size_t k = 1; k + 1 < files.size(); ++k)
            if (files[k].second.find(g.text) != std::string::npos) ++seen;
        CB_CHECK_EQ(seen, 1);
    }
});

}  // namespace
}  // namespace cb::decompile::pe_split
