// java/projects/minecraft/port_input.cpp -- see port_input.hpp.
#include "java/projects/minecraft/port_input.hpp"

#include <cctype>
#include <format>

#include "java/projects/minecraft/workspace.hpp"

namespace cb::java::projects::minecraft {

namespace {

bool pi_digit(char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }

// A version at `i` of `s`: [a|b|c|rd-|inf-|in-]digits(.digits)*(_suffix)? -- returns its length, 0 when there is none.
std::size_t pi_version_at(std::string_view s, std::size_t i) {
    std::size_t j = i;
    for (const std::string_view prefix : {"rd-", "inf-", "in-", "a", "b", "c"}) {
        if (s.substr(i, prefix.size()) == prefix && i + prefix.size() < s.size() && pi_digit(s[i + prefix.size()])) {
            j = i + prefix.size();
            break;
        }
    }
    if (j >= s.size() || !pi_digit(s[j])) return 0;
    const bool dated = j > i && s[j - 1] == '-';   // inf-20100618, rd-132211: digits alone
    std::size_t k = j;
    while (k < s.size() && pi_digit(s[k])) ++k;
    bool dotted = false;
    while (k + 1 < s.size() && s[k] == '.' && pi_digit(s[k + 1])) {
        dotted = true;
        k += 1;
        while (k < s.size() && pi_digit(s[k])) ++k;
    }
    if (!dotted && !dated) return 0;   // a lone number is not a version
    if (k + 1 < s.size() && s[k] == '_' && std::isalnum(static_cast<unsigned char>(s[k + 1]))) {   // c0.30_01c
        ++k;
        while (k < s.size() && std::isalnum(static_cast<unsigned char>(s[k]))) ++k;
    }
    return k - i;
}

std::string pi_lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

}  // namespace

std::string version_from_name(std::string_view stem) {
    const std::string s = pi_lower(stem);
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (i > 0 && std::isalnum(static_cast<unsigned char>(s[i - 1])) && !pi_digit(s[i])) continue;   // a version starts a word
        if (i > 0 && pi_digit(s[i - 1])) continue;
        if (const std::size_t n = pi_version_at(s, i); n > 0) return s.substr(i, n);
    }
    return {};
}

std::optional<port::Workspace> recognise_workspace(const std::filesystem::path& dropped) {
    const std::optional<workspace::Workspace> found = workspace::find(dropped);
    if (!found) return std::nullopt;
    port::Workspace w;
    w.root = found->root;
    w.project = found->project;
    w.java_src = found->java_src;
    w.java_files = found->java_files;
    w.jar = found->jar;
    w.libraries = found->libraries;
    w.entry_class = found->entry_class;
    w.version = found->version;
    w.title = "a Minecraft workspace";
    w.what = std::format("Minecraft workspace (Minecraft {}, {} Java files)", w.version.empty() ? "?" : w.version, w.java_files);
    w.converted = std::format("Converted the whole Minecraft workspace (Minecraft {}): {} Java files", w.version, w.java_files);
    return w;
}

port::Recogniser recogniser() {
    port::Recogniser r;
    r.workspace = recognise_workspace;
    r.version_from_name = version_from_name;
    r.decompile_step = [](std::string_view version) { return "Decompile Minecraft " + std::string(version) + " to Java"; };
    r.program = "Minecraft";
    r.scan.jar_names = {"deobfuscated.jar", "minecraft.jar"};
    r.scan.sound_folders = {"newsound", "newmusic"};
    return r;
}

}  // namespace cb::java::projects::minecraft
