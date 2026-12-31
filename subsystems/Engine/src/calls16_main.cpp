// cb_calls16 ORIGINAL FOLDER [IMAGE]: a 16-bit module that is built, its calls checked again without compiling. FOLDER is the build's: m.map (the link map), m.lnk (the
// link list) and the objects it names; IMAGE is the module built, by default the file in FOLDER named as the original.
//
// It prints the functions kept as C whose calls are not the original's: those a check let through that was less exact than this one. IT CANNOT FIND the functions such a
// check refused wrongly: they are the original's instructions in the finished module, and only a new build tries their C again. Nor does it see branches that
// give one function another branch's number of bytes: the calls compare by which numbers there are, as each compiler orders, joins and repeats them in its own way.
//
// cb_calls16 --own ORIGINAL FOLDER [NAME ...]: the check of the check. The functions of such a module that are not in C are the original's own instructions at another
// place, so the check that runs a function beside the original has to find each of them the same. Where it does not, either the check is wrong, and C it refused in the
// same words may have been right, or the build wrote an address wrong (COMMDLG's 3:19F6 had 0 for the place of a function that had moved). NAME: only these. The check's
// own mistakes that are known, each with its reason, are in config/build/own_not_the_same.txt; any other one is an error.
//
// Exit code: 0 none (--own: none but the known), 1 some, 2 it could not be done.
#include <algorithm>
#include <cstdio>
#include <format>
#include <map>
#include <span>
#include <string>
#include <vector>

#include "build/module.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "decompile/capstone_provider.hpp"
#include "engine/lane_kit.hpp"
#include "formats/omf.hpp"
#include "verify/gate16/isolated16.hpp"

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

int run_own(const stdfs::path& original, const stdfs::path& folder, std::span<char* const> asked) {
    namespace gate16 = cb::verify::gate16;
    const stdfs::path image = folder / cb::text::lower(cb::fs::to_text(original.filename()));
    for (const stdfs::path& file : {original, image, folder / "m.map", folder / "m.lnk"})
        if (!stdfs::is_regular_file(file)) throw cb::UsageError(std::format("{} is not there", cb::fs::to_text(file)));
    const std::vector<std::string> in_c = functions_in_c(folder, cb::fs::read_text(folder / "m.lnk"));
    cb::engine::LaneKit kit(cb::config::current());
    const gate16::Isolated16Spec spec = kit.isolated16_spec();
    gate16::Isolated16Options options;
    options.image = image;
    options.tables = spec.tables(original);
    const std::map<std::string, cb::core16::SegOff> built = gate16::built_places(folder);
    std::vector<std::string> names(asked.begin(), asked.end());
    if (names.empty())
        for (const auto& [name, function] : options.tables->funcs)
            if (options.tables->place.contains(name) && built.contains(name)) names.push_back(name);
    const std::size_t all = names.size();
    std::erase_if(names, [&](const std::string& name) { return std::binary_search(in_c.begin(), in_c.end(), name); });
    if (names.size() != all && !asked.empty()) print(std::format("({} of the functions asked for are in C, and left out)", all - names.size()));
    const std::string list = cb::fs::read_text(cb::config::current().config_root() / "build" / "own_not_the_same.txt");
    const auto known = cb::build::module::kept_as_asm(list, cb::text::lower(cb::fs::to_text(original.filename())));   // (written as that list is)
    std::size_t same = 0, different = 0, not_judged = 0, listed = 0;
    for (const gate16::Isolated16Answer& answer : gate16::Isolated16(spec).check(original, folder, names, options)) {
        if (answer.verdict == cb::store::Verdict::Equivalent) {
            ++same;
            continue;
        }
        if (known.contains(answer.name)) {
            ++listed;
            print(std::format("{}: known: {}", answer.name, known.at(answer.name)));
            continue;
        }
        ++(answer.verdict == cb::store::Verdict::Divergent ? different : not_judged);
        print(std::format("{}: {}: {}", answer.name, cb::store::word(answer.verdict), answer.why));
    }
    print(std::format("{}: {} functions that are the original's instructions: {} the same, {} known, {} not judged, {} found different", cb::fs::to_text(original.filename()), names.size(),
                      same, listed, not_judged, different));
    return different + not_judged == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    const bool own = argc >= 2 && std::string_view(argv[1]) == "--own";
    if (own ? argc < 4 : argc != 3 && argc != 4) {
        print("cb_calls16 ORIGINAL FOLDER [IMAGE]\ncb_calls16 --own ORIGINAL FOLDER [NAME ...]");
        return 2;
    }
    cb::decompile::install_capstone_provider();   // the Capstone API on CodeBreaker's own disassembler, as codebreaker.exe's main does
    try {
        if (own) {
            cb::engine::install_lane_makers();   // (the check makes the types of a function's arguments with the 16-bit lane)
            return run_own(argv[2], argv[3], std::span<char* const>(argv + 4, static_cast<std::size_t>(argc - 4)));
        }
        const stdfs::path original = argv[1], folder = argv[2];
        return run(original, folder, argc == 4 ? stdfs::path(argv[3]) : folder / cb::text::lower(cb::fs::to_text(original.filename())));
    } catch (const std::exception& e) {
        print(std::format("not checked: {}", e.what()));
        return 2;
    }
}
