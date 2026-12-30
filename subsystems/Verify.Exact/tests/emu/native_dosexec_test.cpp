#include "core/dynlib.hpp"
#include "exact/emu/native_dosexec.hpp"

#include "core/fs.hpp"
#include "core/sys.hpp"
#include "core/testing.hpp"
#include <string>

// (dosexec.h pulls in Unicorn's headers, which do not compile warning-free: the two functions are declared as it does)
namespace cbd {
wchar_t simple_lower(wchar_t c);
std::wstring normcase(const std::wstring &p);
}  // namespace cbd

namespace {

using namespace cb;
using namespace cb::exact::emu;
namespace nd = cb::exact::emu::native_dosexec;

// nothing the environment says may reach the cases below
struct CleanEnvironment {
    fs::ScopedEnv a{"CB_NATIVE_DOSEXEC", std::nullopt}, b{"DOSRUN_DPMI_LIMIT", std::nullopt}, c{"DOSRUN_DRIVE", std::nullopt},
        d{"DOSRUN_DEBUG", std::nullopt}, f{"CB_UNICORN_DLL", std::nullopt};
};

}  // namespace

CB_TEST("exact.emu.native_dosexec.the_switch_is_off_by_zero_off_no_or_false", [] {
    CleanEnvironment clean;
    CB_CHECK(!nd::switched_off());
    for (const char* off : {"0", "off", "OFF", "No", "false", " False "}) {
        fs::ScopedEnv env("CB_NATIVE_DOSEXEC", off);
        CB_CHECK(nd::switched_off());
    }
    for (const char* on : {"1", "on", "yes", "true", "", "anything"}) {
        fs::ScopedEnv env("CB_NATIVE_DOSEXEC", on);
        CB_CHECK(!nd::switched_off());
    }
});

CB_TEST("exact.emu.native_dosexec.the_limits_come_from_the_environment_and_a_bad_value_is_ignored", [] {
    CleanEnvironment clean;
    const dos::Limits defaults = nd::limits_from_environment();
    CB_CHECK_EQ(defaults.fast_limit, 20.0);
    CB_CHECK_EQ(defaults.dpmi_limit, 300.0);
    CB_CHECK_EQ(defaults.drive, 2);
    CB_CHECK(!defaults.debug);
    CB_CHECK_EQ(nd::limits_from_environment(45).fast_limit, 45.0);

    fs::ScopedEnv limit("DOSRUN_DPMI_LIMIT", "12.5");
    fs::ScopedEnv drive("DOSRUN_DRIVE", "3");
    fs::ScopedEnv debug("DOSRUN_DEBUG", "1");
    const dos::Limits set = nd::limits_from_environment();
    CB_CHECK_EQ(set.dpmi_limit, 12.5);
    CB_CHECK_EQ(set.drive, 3);
    CB_CHECK(set.debug);

    fs::ScopedEnv bad_limit("DOSRUN_DPMI_LIMIT", "soon");
    fs::ScopedEnv bad_drive("DOSRUN_DRIVE", "C");
    fs::ScopedEnv empty_debug("DOSRUN_DEBUG", "");
    const dos::Limits bad = nd::limits_from_environment();
    CB_CHECK_EQ(bad.dpmi_limit, 300.0);
    CB_CHECK_EQ(bad.drive, 2);
    CB_CHECK(!bad.debug);
});

// Where Unicorn is found with nothing set: beside the programs, where a download has it too, else in the checkout
static bool found_by_default(const nd::Places& found, const std::filesystem::path& checkout) {
    const std::string name = cb::DynLib::file_name_for("unicorn");
    for (const std::filesystem::path& dir : cb::DynLib::search_dirs())
        if (std::filesystem::is_regular_file(dir / name)) return fs::same_path(found.unicorn, dir / name);
    return fs::same_path(found.unicorn, checkout / "thirdparty" / "Bundled" / "bin" / name);
}

CB_TEST("exact.emu.native_dosexec.unicorn_is_found_by_environment_or_in_the_checkout", [] {
    CleanEnvironment clean;
    fs::ScopedTempDir dir("dosexec");
    CB_CHECK(found_by_default(nd::locate(config::Config::load(dir.path())), dir.path()));
    fs::ScopedEnv unicorn("CB_UNICORN_DLL", "C:/mine/unicorn.dll");
    CB_CHECK(fs::same_path(nd::locate(config::Config::load(dir.path())).unicorn, "C:/mine/unicorn.dll"));
});

CB_TEST("exact.emu.native_dosexec.a_unicorn_that_is_not_there_is_a_reason_not_a_crash", [] { cb::testing::require_unicorn();
    CleanEnvironment clean;
    const nd::Opened opened = nd::open({"C:/no/such/unicorn.dll"});
    CB_CHECK(!opened.usable());
    CB_CHECK_EQ(opened.why.size(), 1u);
});

CB_TEST("exact.emu.native_dosexec.switched_off_it_loads_nothing_and_says_so", [] {
    CleanEnvironment clean;
    fs::ScopedEnv off("CB_NATIVE_DOSEXEC", "0");
    const nd::Opened opened = nd::open({"C:/no/such/unicorn.dll"});
    CB_CHECK(!opened.usable());
    CB_CHECK(opened.why[0].find("switched off") != std::string::npos);
});

// The real executive, on the Unicorn the program finds.
CB_TEST("exact.emu.native_dosexec.the_real_executive_starts", [] {
    const nd::Opened opened = nd::open(nd::locate(config::current()));
    CB_CHECK(opened.usable());
    CB_CHECK(opened.why.empty());
});

// A MemFS key is the same text on every system: the case mapping is the table's, not the host's locale's.
CB_TEST("exact.emu.native_dosexec.path_keys_fold_case_the_same_everywhere", [] {
    CB_CHECK(cbd::normcase(L"C:/Dir/FILE.TXT") == L"c:\\dir\\file.txt");
    CB_CHECK(cbd::simple_lower(L'\u00C9') == L'\u00E9');   // E acute
    CB_CHECK(cbd::simple_lower(L'\u00D7') == L'\u00D7');   // the multiplication sign has no lower case
    CB_CHECK(cbd::simple_lower(L'\u0416') == L'\u0436');   // Zhe
    CB_CHECK(cbd::simple_lower(L'\u03A3') == L'\u03C3');   // Sigma
    CB_CHECK(cbd::simple_lower(L'\u0100') == L'\u0101');
    CB_CHECK(cbd::simple_lower(L'\u0101') == L'\u0101');
});
