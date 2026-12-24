// Tests of the source score (build/source_score.hpp): functions found in C text, the counts of each kind, and the pairing.
#include "build/source_score.hpp"

#include "core/fs.hpp"
#include "core/testing.hpp"

namespace {

using namespace cb;
namespace ss = cb::build::source_score;

CB_TEST("build.source_score.functions_and_counts", [] {
    const std::string curated = "/* LZInit -- start. */\nHFILE FAR PASCAL LZInit(HFILE hfSrc)\n{\n    int idx;\n"
                                "    if (g_ahlz[idx] != 0) return (HFILE)LZERROR_GLOBALLOC;\n    while (idx) idx--;\n    return hfSrc;\n}\n";
    const std::string generated = "#include \"m.h\"\n\nint2 __stdcall16far __export LZINIT(a1)\nint2 a1;\n{\n  int2 iVar2;\n"
                                  "  if (*(int2 *)(iVar2 * 2 + 0x10) != 0) goto LAB_1;\n  iVar2 = sub_8_00AA(a1);\n  return -5;\nLAB_1:\n"
                                  "  return a1;\n}\n";
    const auto cf = ss::functions_of(curated, "lzread.c");
    const auto gf = ss::functions_of(generated, "s02/LZINIT.c");
    CB_CHECK_EQ(cf.size(), std::size_t{1});
    CB_CHECK_EQ(gf.size(), std::size_t{1});
    CB_CHECK_EQ(cf[0].name, std::string("LZInit"));
    CB_CHECK_EQ(gf[0].segment, 2);
    CB_CHECK_EQ(cf[0].comments, 1);
    const ss::Counts c = ss::count(cf[0]), g = ss::count(gf[0]);
    CB_CHECK_EQ(c.at("named_constants"), 1L);
    CB_CHECK_EQ(c.at("loops"), 1L);
    CB_CHECK_EQ(g.at("gotos"), 1L);
    CB_CHECK_EQ(g.at("raw_globals"), 1L);
    CB_CHECK_EQ(g.at("placeholder_functions"), 1L);
    CB_CHECK_EQ(g.at("placeholder_params"), 4L);
    CB_CHECK_EQ(g.at("placeholder_locals"), 3L);
    CB_CHECK_EQ(c.at("placeholder_locals"), 0L);
});

CB_TEST("build.source_score.pairs_by_name_address_and_order", [] {
    fs::ScopedTempDir cur("cb-score-cur"), gen("cb-score-gen");
    fs::write_text(cur.path() / "lzread.c", "HFILE FAR PASCAL LZInit(HFILE h)\n{\n  return h;\n}\n");
    fs::write_text(cur.path() / "lzhdr.c", "WORD read_header(void)\n{\n  return 1;\n}\nint FUN_1038_01a2(void)\n{\n  return 0;\n}\n");
    fs::write_text(cur.path() / "DECOMPILE_MANIFEST.json", R"({"segments": {"8": {"file": "lzhdr.c"}}})");
    fs::write_text(gen.path() / "s02/LZINIT.c", "int2 __stdcall16far LZINIT(a1)\nint2 a1;\n{\n  return a1;\n}\n");
    fs::write_text(gen.path() / "s08/sub_8_00AA.c", "int2 sub_8_00AA(void)\n{\n  return 1;\n}\n");
    fs::write_text(gen.path() / "s08/sub_8_01A2.c", "int2 sub_8_01A2(void)\n{\n  return 0;\n}\n");
    const ss::Score s = ss::score(cur.path(), gen.path());
    CB_CHECK_EQ(s.pairs.size(), std::size_t{3});
    CB_CHECK(s.unpaired_curated.empty());
    for (const ss::Pair& p : s.pairs) {
        if (p.curated.name == "LZInit") CB_CHECK_EQ(p.how, std::string("name"));
        if (p.curated.name == "FUN_1038_01a2") CB_CHECK_EQ(p.generated.name, std::string("sub_8_01A2"));
        if (p.curated.name == "read_header") CB_CHECK_EQ(p.generated.name, std::string("sub_8_00AA"));
    }
    CB_CHECK(s.gap.at("names") > 0);
});

}  // namespace
