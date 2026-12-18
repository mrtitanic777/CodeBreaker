#include "translate/frontends/java/jar.hpp"

#include <system_error>

#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/tools.hpp"

namespace cb::java::jar {

namespace stdfs = std::filesystem;

namespace {

// `name` on PATH: the first directory holding name + one of PATHEXT's extensions. Does not look in the current
// directory (a program of that name there is not what a user asking for `java` means).
std::optional<stdfs::path> which(std::string_view name) { return fs::which(name); }

}  // namespace

std::optional<stdfs::path> find_java(const Settings& settings, const std::optional<stdfs::path>& explicit_java) {
    auto is_file = [](const stdfs::path& p) {
        std::error_code ec;
        return !p.empty() && stdfs::is_regular_file(p, ec);
    };
    const stdfs::path& wanted = (explicit_java && !explicit_java->empty()) ? *explicit_java : settings.java;
    if (is_file(wanted)) return wanted;
    if (auto home = env::get("JAVA_HOME"); home && !home->empty()) {
        stdfs::path candidate = fs::from_text(*home) / "bin" / cb::tools::exe_name("java");
        if (is_file(candidate)) return candidate;
    }
    return which("java");
}

}  // namespace cb::java::jar
