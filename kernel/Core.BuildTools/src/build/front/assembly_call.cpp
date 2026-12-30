#include "build/front/assembly_call.hpp"

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace cb::build::front {
namespace {

constexpr std::size_t kFiles = 4;                   // the source, the object, the listing, the cross references: the last words of MASM's line
constexpr std::string_view kNoFile = "NUL";

std::string listing_of(const CommandLine& command, const CommandLine::Source& source) {
    if (!command.assembly.listing) return std::string(kNoFile);
    const std::string& name = *command.assembly.listing;
    return name.empty() || name.ends_with('/') || name.ends_with('\\') ? name + base_name(source.path) + ".lst" : name;
}

}  // namespace

std::vector<std::string> masm_arguments(const CommandLine& command, const CommandLine::Source& source, const std::vector<std::string>& standard_folders) {
    std::vector<std::string> out;
    for (const std::string& d : command.assembly.definitions) out.push_back("-D" + d);
    for (const std::string& f : command.include_folders) out.push_back("-I" + f);
    std::string standard;                           // (also with /X)
    for (const std::string& f : standard_folders) standard += (standard.empty() ? "" : ";") + f;
    if (!standard.empty()) out.push_back("-I" + standard);
    if (command.symbols) out.emplace_back("-Zi");
    else if (command.line_numbers) out.emplace_back("-Zd");
    for (const std::string& a : command.assembly.arguments) out.push_back("-" + a);
    out.push_back(source.path + ",");
    out.push_back(command.object_of(source) + ",");
    out.push_back(listing_of(command, source) + ",");
    out.emplace_back(kNoFile);
    return out;
}

std::vector<std::string> ml_arguments(const std::vector<std::string>& masm) {
    static constexpr std::array<std::pair<std::string_view, std::string_view>, 3> kCases{{{"-Mx", "/Cx"}, {"-Ml", "/Cp"}, {"-Mu", "/Cu"}}};
    const auto file = [&](std::size_t which) {
        std::string name = masm[masm.size() - kFiles + which];
        if (name.ends_with(',')) name.pop_back();
        return name;
    };
    std::vector<std::string> out{"/nologo", "/c", "/Zm"};       // (/Zm: the language of MASM 5.1)
    for (std::size_t i = 0; i + kFiles < masm.size(); ++i) {
        const std::string& a = masm[i];
        if (a.starts_with("-I") && a.find(';') != std::string::npos) continue;      // (INCLUDE)
        const auto known = std::ranges::find(kCases, a, &std::pair<std::string_view, std::string_view>::first);
        out.push_back(known == kCases.end() ? a : std::string(known->second));
    }
    if (file(2) != kNoFile) out.push_back("/Fl" + file(2));
    out.push_back("/Fo" + file(1));
    out.push_back(file(0));
    return out;
}

}  // namespace cb::build::front
