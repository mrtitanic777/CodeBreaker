// cb-unity: alone (helpers named for what they do here)
#include "translate/frontends/java/jar.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"

namespace jar = cb::java::jar;
namespace fs = cb::fs;
using std::filesystem::path;

// Notes:
//  - the PATH search does not look in the current directory first;
//  - settings arrive as a jar::Settings value instead of being read from settings.json inside the module.
// (These tests run the flows against a batch-file fake `java`.)

namespace {

void put(const path& root, const std::string& rel, const std::string& content = "") {
    fs::write_text(root / path(rel), content);
}

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    for (std::string_view piece : cb::text::split(s, sep)) out.emplace_back(piece);
    return out;
}

}  // namespace

CB_TEST("java.jar.find_java", [] {
    CB_WINDOWS_ONLY("it runs java.exe stand-ins written as .cmd files");
    fs::ScopedTempDir tmp("cb_jar_test");
    const path& d = tmp.path();
    put(d, "home/bin/java.exe", "x");
    put(d, "pathdir/java.exe", "x");
    put(d, "mine/java.exe", "x");
    put(d, "other/javaw.exe", "x");
    fs::make_dirs(d / "nothing");
    jar::Settings s;
    s.java = d / "mine/java.exe";
    // settings.java first, then an explicit one wins over it
    {
        fs::ScopedEnv home("JAVA_HOME", (d / "home").string());
        auto got = jar::find_java(s);
        CB_CHECK(got && fs::same_path(*got, d / "mine/java.exe"));
        got = jar::find_java(s, d / "other/javaw.exe");
        CB_CHECK(got && fs::same_path(*got, d / "other/javaw.exe"));
        // an explicit path that does not exist falls through to the next source (settings are not consulted)
        got = jar::find_java(s, d / "nowhere.exe");
        CB_CHECK(got && fs::same_path(*got, d / "home/bin/java.exe"));
    }
    s.java = d / "nothere.exe";
    {
        fs::ScopedEnv home("JAVA_HOME", (d / "home").string());
        auto got = jar::find_java(s);
        CB_CHECK(got && fs::same_path(*got, d / "home/bin/java.exe"));
    }
    {
        fs::ScopedEnv home("JAVA_HOME", (d / "nowhere").string());
        fs::ScopedEnv path_var("PATH", (d / "pathdir").string());
        auto got = jar::find_java(s);
        CB_CHECK(got && fs::same_path(*got, d / "pathdir/java.exe"));
    }
    {
        fs::ScopedEnv home("JAVA_HOME", std::nullopt);
        fs::ScopedEnv path_var("PATH", (d / "nothing").string() + ";" + (d / "pathdir").string());   // second entry has it
        auto got = jar::find_java(s);
        CB_CHECK(got && fs::same_path(*got, d / "pathdir/java.exe"));
    }
    {
        fs::ScopedEnv home("JAVA_HOME", (d / "nowhere").string());
        fs::ScopedEnv path_var("PATH", (d / "nothing").string());
        CB_CHECK(!jar::find_java(s));
    }
});

