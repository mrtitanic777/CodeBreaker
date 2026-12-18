// recompile/title_config: a title configuration in XenonRecomp's TOML (the Dashboard's modules' form), read for the one recompiler.
#include "recompile/title_config.hpp"

#include "core/error.hpp"
#include "core/testing.hpp"

using namespace cb;
namespace tc = cb::recompile::title_config;

namespace {

constexpr const char* kModule = R"([main]
# a comment, with "quotes" and # inside
file_path = "../../data/hud.xex"
out_directory_path = "../ppc"
switch_table_file_path = "hud_switch_tables.toml"
symbol_suffix = "_hud"
suffix_function_names = true
skip_lr = false
skip_msr = true
ctr_as_local = true
xer_as_local = true
reserved_as_local = true
cr_as_local = true
non_argument_as_local = false
non_volatile_as_local = true
relocatable_code = true
savegprlr_14_address = 0x913F8E80
restgprlr_14_address = 0x913F8ED0   # trailing comment
setjmp_address = 0x913F0000
functions = [
    { address = 0x913F0140, size = 0x430 },
    { address = 0x913F89B8, size = 0xFC },
]

[[midasm_hook]]
name = "XamDiagSysExtFile"
address = 0x816EDDD4
registers = ["r3", "r1", "cr6", "ctr", "fpscr", "v127"]

[[midasm_hook]]
name = "Dash1888ResumeParent"
address = 0x92164004
jump_address_on_true = 0x92164008
)";

}  // namespace

CB_TEST("recompile.title_config.reads_a_dashboard_module", [] {
    const tc::TitleConfig c = tc::parse(kModule, "C:/d/modules/hud/config", "hud.toml");
    CB_CHECK(c.file == std::filesystem::path("C:/d/modules/data/hud.xex").lexically_normal());
    CB_CHECK(c.out_directory == std::filesystem::path("C:/d/modules/hud/ppc").lexically_normal());
    CB_CHECK(c.switch_tables.has_value());
    CB_CHECK_EQ(c.symbol_suffix, std::string("_hud"));
    CB_CHECK(c.suffix_function_names);
    CB_CHECK(c.settings.skip_msr && c.settings.ctr_as_local && c.settings.xer_as_local && c.settings.cr_as_local && c.settings.non_volatile_as_local);
    CB_CHECK(!c.settings.skip_lr && !c.settings.non_argument_as_local);
    CB_CHECK(c.relocatable);
    CB_CHECK_EQ(c.facts.addresses.at("savegprlr_14_address"), 0x913F8E80u);
    CB_CHECK_EQ(c.facts.addresses.at("restgprlr_14_address"), 0x913F8ED0u);
    CB_CHECK_EQ(c.facts.addresses.at("setjmp_address"), 0x913F0000u);
    CB_CHECK(!c.facts.addresses.contains("savefpr_14_address"));   // an absent helper is absent
    CB_CHECK_EQ(c.facts.functions.size(), std::size_t{2});
    CB_CHECK(c.facts.functions[1].address == 0x913F89B8u && c.facts.functions[1].size == 0xFCu);
    CB_CHECK_EQ(c.hooks.size(), std::size_t{2});
    CB_CHECK_EQ(c.hooks.at(0x816EDDD4).registers.size(), std::size_t{6});
    CB_CHECK(!c.hooks.at(0x816EDDD4).returns_bool());
    CB_CHECK(c.hooks.at(0x92164004).returns_bool());
    CB_CHECK_EQ(c.hooks.at(0x92164004).jump_address_on_true, 0x92164008u);
    const auto o = tc::options(c, {}, "header");
    CB_CHECK(o.relocatable && o.settings && o.facts && o.hooks.size() == 2 && o.suffix_function_names);
});

CB_TEST("recompile.title_config.refuses_what_the_form_does_not_have", [] {
    const std::string head = "[main]\nfile_path = \"a.xex\"\nout_directory_path = \"ppc\"\n";
    CB_CHECK_THROWS_AS(ParseError, (void)tc::parse(head + "skip_everything = true\n", "C:/x"));        // a key nobody reads
    CB_CHECK_THROWS_AS(ParseError, (void)tc::parse(head + "[other]\nx = 1\n", "C:/x"));
    CB_CHECK_THROWS_AS(ParseError, (void)tc::parse("[main]\nout_directory_path = \"ppc\"\n", "C:/x"));   // no file_path
    CB_CHECK_THROWS_AS(ParseError, (void)tc::parse(head + "[[midasm_hook]]\nname = \"H\"\naddress = 0x10\nregisters = [\"q7\"]\n", "C:/x"));
    CB_CHECK_THROWS_AS(ParseError, (void)tc::parse(head + "[[midasm_hook]]\nname = \"H\"\naddress = 0x10\nreturn = true\njump_address = 0x20\n", "C:/x"));
    CB_CHECK_THROWS_AS(ParseError, (void)tc::parse(head + "[[midasm_hook]]\nname = \"H\"\naddress = 0x10\nreturn = true\nreturn_on_true = true\n", "C:/x"));
    CB_CHECK_THROWS_AS(ParseError, (void)tc::parse(head + "skip_lr = 1\n", "C:/x"));
    // the defaults: every setting false, nothing relocatable, no hooks
    const tc::TitleConfig c = tc::parse(head, "C:/x");
    CB_CHECK(!c.relocatable && c.hooks.empty() && !c.settings.skip_msr && !c.switch_tables);
});

CB_TEST("recompile.title_config.patch_files_and_invalid_instructions", [] {
    const tc::TitleConfig c = tc::parse("[main]\nfile_path = \"default.xex\"\npatch_file_path = \"default.xexp\"\npatched_file_path = \"patched.xex\"\n"
                                        "out_directory_path = \"ppc\"\ninvalid_instructions = [\n    { data = 0x00000000, size = 4 },\n    { data = 0xFFFFFFFF, size = 8 },\n]\n",
                                        "C:/t");
    CB_CHECK(c.patch && *c.patch == std::filesystem::path("C:/t/default.xexp").lexically_normal());
    CB_CHECK(c.patched && *c.patched == std::filesystem::path("C:/t/patched.xex").lexically_normal());
    CB_CHECK_EQ(c.invalid_words.size(), std::size_t{2});
    CB_CHECK_EQ(c.invalid_words.at(0xFFFFFFFF), 8u);
    CB_CHECK_EQ(tc::options(c, {}, "").invalid_words.size(), std::size_t{2});
    CB_CHECK_THROWS_AS(ParseError, (void)tc::parse("[main]\nfile_path = \"a\"\nout_directory_path = \"p\"\ninvalid_instructions = [ { data = 0, size = 3 } ]\n", "C:/t"));
});
