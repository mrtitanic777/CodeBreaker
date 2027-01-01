#include "build/front/link_words.hpp"

#include <functional>
#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>
#include <vector>

namespace cb::build::front {
namespace {

// The text between two others in a line, the first of them after `from`.
std::optional<std::string> between(const std::string& line, std::string_view before, std::string_view after) {
    const std::size_t at = line.find(before);
    if (at == std::string::npos) return std::nullopt;
    const std::size_t start = at + before.size(), end = after.empty() ? line.size() : line.rfind(after);
    if (end == std::string::npos || end < start) return std::nullopt;
    return line.substr(start, end - start);
}

std::string without_folder(const std::string& path) { return path.substr(path.find_last_of("/\\:") + 1); }

// folder/a.lib(b.obj) as it is without the folder; a.obj(a.obj) is a.obj.
std::string place(const std::string& given) {
    const std::size_t bracket = given.rfind('(');
    if (bracket == std::string::npos) return without_folder(given);
    const std::string file = without_folder(given.substr(0, bracket));
    std::string module = given.substr(bracket + 1);
    if (!module.empty() && module.back() == ')') module.pop_back();
    const bool is_library = file.size() > 4 && (file.ends_with(".lib") || file.ends_with(".LIB") || file.ends_with(".Lib"));
    return is_library ? file + "(" + without_folder(module) + ")" : file;
}

class Translation {
public:
    Translation(const LinkFiles& files, bool is_16)
        : program_(without_folder(files.program)), library_(without_folder(files.library)), exports_(without_folder(files.exports)), order_(without_folder(files.order)), files_(files), is_16_(is_16) {}

    std::string run(const std::string& said) {
        std::istringstream in(said);
        for (std::string line; std::getline(in, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (const auto library = between(line, ": the library ", " is not there")) return missing_library(*library);
            if (const auto object = between(line, ": the object ", " is not there")) return is_16_ ? "LINK : fatal error L1093: " + *object + " : object file not found\n" : "LINK : error LNK1104: cannot open file \"" + *object + "\"\n";
            if (const auto made = between(line, ": the resources ", " are not there"); made && !is_16_) return "LINK : error LNK1104: cannot open file \"" + *made + "\"\n";
            if (const auto name = between(line, ": the export ", " is nowhere"); name && !is_16_) {
                missing_exports_.push_back(*name);
                continue;
            }
            if (const auto name = between(line, ": the order names ", ", which is nowhere")) {
                out_ += order_ + " : warning LNK4037: \"" + *name + "\" does not exist; ignored\n";
                continue;
            }
            if (const auto name = between(line, ": the order names ", ", which has no section to itself")) {
                out_ += order_ + " : warning LNK4065: \"" + *name + "\" cannot be ordered; ignored\n";
                continue;
            }
            if (is_16_ && line.find(": nothing says where the program starts") != std::string::npos) {
                has_start_ = false;
                continue;
            }
            if (is_16_ && line.find(": the program has no stack") != std::string::npos) {
                if (!files_.has_stack_size) out_.insert(0, "LINK : warning L4021: no stack segment\n");       // (LINK says it first)
                continue;
            }
            if (is_16_ && line.find(": the stack has less than 512 bytes") != std::string::npos) continue;       // (LINK does not mind)
            if (!defined_twice(line) && !not_exported(line) && !undefined(line)) out_ += line + "\n";
        }
        // LINK makes the import library first and ends when that fails.
        if (!missing_exports_.empty() && !exports_.empty()) {
            std::ranges::sort(missing_exports_);
            for (const std::string& name : missing_exports_) say_undefined(exports_, name);
            placed_.insert(missing_exports_.begin(), missing_exports_.end());
            return out_ + program_ + " : error LNK1120: " + std::to_string(placed_.size()) + " unresolved externals\n";
        }
        if (!missing_exports_.empty()) {
            out_ = before_places_;
            for (const std::string& name : missing_exports_) say_undefined("LINK", name);
            return out_ + library_ + " : error LNK1120: " + std::to_string(missing_exports_.size()) + " unresolved externals\nLINK : error LNK1141: failure during build of exports file\n";
        }
        for (const std::string& name : unplaced_)
            if (!placed_.contains(name)) say_undefined("LINK", name);
        if (!has_start_ && files_.is_for_windows) {
            out_ += "LINK : fatal error L4038: program has no starting address\n";
        } else if (is_16_) {
            // (a program for DOS begins with its first byte then)
            if (!has_start_) out_ += files_.is_one_segment ? "LINK : warning L4055: start address not equal to 0x100 for /TINY\n" : "LINK : warning L4038: program has no starting address\n";
            if (errors_ == 1) out_ += "\nThere was 1 error detected\n";
            else if (errors_ > 1) out_ += "\nThere were " + std::to_string(errors_) + " errors detected\n";
        } else if (stops_ && !(placed_.empty() && unplaced_.empty())) {
            std::set<std::string> names = placed_;
            names.insert(unplaced_.begin(), unplaced_.end());
            out_ += program_ + " : error LNK1120: " + std::to_string(names.size()) + " unresolved externals\n";
        } else if (twice_ != 0) {
            out_ += program_ + " : error LNK1169: one or more multiply defined symbols found\n";
        }
        return std::move(out_);
    }

private:
    std::string missing_library(const std::string& name) const {
        return is_16_ ? "LINK : fatal error L4051: " + name + " : cannot find library\n" : "LINK : error LNK1104: cannot open file \"" + name + "\"\n";
    }
    bool defined_twice(const std::string& line) {
        const auto name = between(line, ") has ", "; the first one stays");
        const auto where = between(line, ": module ", " has ");
        if (!name || !where) return false;
        const bool is_error = line.starts_with("Error: ");
        constexpr std::string_view kAgain = " once more", kAfter = " after ";
        const std::size_t again = name->find(kAgain);
        if (again == std::string::npos) return false;
        const std::size_t after = name->find(kAfter, again);
        const std::string symbol = name->substr(0, again), at = place(*where);
        if (is_16_) {
            const bool is_library = at.ends_with(")");
            out_ += at + (is_error ? " : error " : " : warning ") + (is_library ? "L2044: " + symbol + " : symbol multiply defined, use /NOE\n" : "L2025: " + symbol + " : symbol defined more than once\n");
        } else {
            const std::string first = after == std::string::npos ? "" : " already defined in " + place(name->substr(after + kAfter.size()));
            out_ += at + (is_error ? " : error LNK2005: " + symbol + first + "\n" : " : warning LNK4006: " + symbol + first + "; second definition ignored\n");
        }
        twice_ += is_error ? 1 : 0;
        errors_ += is_error ? 1 : 0;
        return true;
    }
    bool not_exported(const std::string& line) {
        const auto name = between(line, ": the export ", " is nowhere");
        if (!name || !is_16_) return false;
        out_ += "LINK : error L2022: " + *name + " : export undefined\n";
        placed_.insert(*name);
        ++errors_;
        return true;
    }
    // Each place that wants the name comes first, then that the name is nowhere.
    bool undefined(const std::string& line) {
        if (line.starts_with("module "))
            if (const auto name = between(line, ") asks for ", ", which is nowhere")) {
                if (placed_.empty()) before_places_ = out_;
                if (placed_.insert(*name).second || !is_16_) say_undefined(place(*between(line, "module ", " asks for ")), *name);
                return true;
            }
        const auto name = between(line, ": nothing has the name ", "");
        if (!name) return false;
        stops_ |= line.starts_with("Error: ");
        unplaced_.insert(*name);
        return true;
    }
    void say_undefined(const std::string& at, const std::string& name) {
        out_ += is_16_ ? at + " : error L2029: '" + name + "' : unresolved external\n" : at + " : error LNK2001: unresolved external symbol \"" + name + "\"\n";
        ++errors_;
    }

    std::string program_, library_, exports_, order_, out_, before_places_;     // (before_places_: what stood before the first missing name)
    std::vector<std::string> missing_exports_;
    LinkFiles files_;
    bool is_16_ = false, stops_ = false, has_start_ = true;
    int twice_ = 0, errors_ = 0;
    std::set<std::string> placed_, unplaced_;
};

}  // namespace

std::string in_words_of_link(const std::string& said, const LinkFiles& files, bool is_16) { return Translation(files, is_16).run(said); }

int exit_code_of_link(const std::string& words) {
    // (measured, each of them: the last error's place among LINK's messages)
    static const std::map<std::string, int, std::less<>> kCodes = {{"1104", 9}, {"1106", 10}, {"1107", 12}, {"1117", 21}, {"1119", 23}, {"1120", 24}, {"1121", 25}, {"1122", 26}, {"1131", 32}, {"1132", 33}, {"1136", 34}, {"1137", 35}, {"1141", 38}, {"1146", 42}, {"1147", 43}, {"1152", 48}, {"1159", 54}, {"1169", 64}, {"1561", 94}};
    constexpr std::string_view kError = " : error LNK";
    const std::size_t at = words.rfind(kError);
    if (at == std::string::npos) return 2;
    const auto known = kCodes.find(std::string_view(words).substr(at + kError.size(), 4));
    return known == kCodes.end() ? 2 : known->second;
}

}  // namespace cb::build::front
