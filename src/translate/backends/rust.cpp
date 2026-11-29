// translate/backends/rust.cpp -- the Rust back end: the rule set a program's source language picks, and the build (see rust.hpp).

#include "translate/backends/rust.hpp"

#include "translate/backends/rust_c.hpp"
#include "translate/backends/rust_java.hpp"

namespace cb::translate::backends::rust {

namespace stdfs = std::filesystem;

std::string source_language(std::span<ir::Node* const> units) {
    std::string found;
    for (const ir::Node* node : units) {
        const auto* unit = ir::get<ir::Unit>(node);
        if (unit == nullptr) throw Decline("a program whose units are not Unit nodes");
        std::string lang;
        if (unit->lang) lang = *unit->lang;
        else if (unit->target && unit->target->language) lang = *unit->target->language;
        else lang = "java";   // L2 from the Java front end says no language
        if (lang == "c++") lang = "cpp";
        if (!found.empty() && found != lang) throw Decline("a program of two languages (" + found + " and " + lang + ")");
        found = lang;
    }
    return found.empty() ? "java" : found;
}

std::span<const std::string_view> rule_sets() {
    static constexpr std::string_view list[] = {"java", "c"};
    return list;
}

rust_emit::Package package(Arena& arena, std::span<ir::Node* const> units, const BuildOptions& options) {
    const std::string lang = source_language(units);
    if (lang == "java") return rust_java::package(arena, units, options.main, options.runtime_dir);
    if (lang == "c") return rust_c::package(arena, units, options.main, options.runtime_dir);
    throw Decline("no Rust rules for " + lang + " yet");
}

std::string program(Arena& arena, std::span<ir::Node* const> units, const std::string& main) {
    BuildOptions options;
    options.main = main;
    return package(arena, units, options).text;
}

Built build(Arena& arena, std::span<ir::Node* const> units, const stdfs::path& out, const BuildOptions& options) {
    rust_emit::Package pkg;
    try {
        pkg = package(arena, units, options);
    } catch (const Decline& declined) {   // a program the back end does not write is an answer, not a failure
        return {std::nullopt, std::string("Decline: ") + declined.what()};
    }
    return rust_emit::build(pkg, out, {options.compiler, options.deny_warnings || source_language(units) == "c", true, options.timeout});
}

}  // namespace cb::translate::backends::rust
