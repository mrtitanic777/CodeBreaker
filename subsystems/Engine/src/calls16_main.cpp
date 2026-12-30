// cb_calls16 ORIGINAL FOLDER [IMAGE]: a 16-bit module that is built, its calls checked again without compiling. FOLDER is the build's: m.map (the link map), m.lnk (the
// link list) and the objects it names; IMAGE is the module built, by default the file in FOLDER named as the original.
//
// It prints the functions kept as C whose calls are not the original's: those a check let through that was less exact than this one. IT CANNOT FIND the functions such a
// check refused wrongly: they are the original's instructions in the finished module, and only a new build tries their C again. Nor does it see branches that
// give one function another branch's number of bytes: the calls compare by which numbers there are, as each compiler orders, joins and repeats them in its own way.
//
// Exit code: 0 none, 1 some, 2 it could not be done.
#include <algorithm>
#include <cstdio>
#include <format>

#include "core/fs.hpp"
#include "core/text.hpp"
#include "decompile/capstone_provider.hpp"
#include "engine/lane_kit.hpp"
#include "formats/omf.hpp"

namespace {

namespace stdfs = std::filesystem;
namespace contract16 = cb::verify::gate16::contract16;

void print(const std::string& line) { std::fputs((line + "\n").c_str(), stdout); }

// The names the objects of functions kept as C give: those in s01, s02d ..., the folders of the original's segments.
std::vector<std::string> functions_in_c(const stdfs::path& folder, std::string_view link) {
    std::vector<std::string> out;
    for (const std::string_view raw : cb::text::lines(link)) {
        const std::string_view line = cb::text::trim(raw);
        if (!line.starts_with("file s") || !line.ends_with(".obj") || line[6] < '0' || line[6] > '9') continue;
        const cb::formats::omf::Object object = cb::formats::omf::read(cb::fs::read_file(folder / std::string(line.substr(5))));
        for (const cb::formats::omf::Public& p : object.publics) out.emplace_back(contract16::undecorated(p.name));
    }
    std::sort(out.begin(), out.end());
    return out;
}

int run(const stdfs::path& original, const stdfs::path& folder, const stdfs::path& image) {
    for (const stdfs::path& file : {original, image, folder / "m.map", folder / "m.lnk"})
        if (!stdfs::is_regular_file(file)) throw cb::UsageError(std::format("{} is not there", cb::fs::to_text(file)));
    print("(not found here: functions refused wrongly before. They are the original's instructions in this module; only a new build tries their C again)");
    const std::vector<std::string> names = functions_in_c(folder, cb::fs::read_text(folder / "m.lnk"));
    cb::engine::LaneKit kit(cb::config::current());
    const std::map<std::string, std::string> refused = contract16::mismatches(kit.describer16(), original, folder, image, names);
    for (const auto& [name, why] : refused) print(std::format("{}: {}", name, why));
    print(std::format("{}: {} functions in C, {} refused", cb::fs::to_text(original.filename()), names.size(), refused.size()));
    return refused.empty() ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 3 && argc != 4) {
        print("cb_calls16 ORIGINAL FOLDER [IMAGE]");
        return 2;
    }
    cb::decompile::install_capstone_provider();   // the Capstone API on CodeBreaker's own disassembler, as codebreaker.exe's main does
    try {
        const stdfs::path original = argv[1], folder = argv[2];
        return run(original, folder, argc == 4 ? stdfs::path(argv[3]) : folder / cb::text::lower(cb::fs::to_text(original.filename())));
    } catch (const std::exception& e) {
        print(std::format("not checked: {}", e.what()));
        return 2;
    }
}
