#include "build/link/library.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <utility>

#include "build/link/fault.hpp"
#include "build/link/omf_reader.hpp"
#include "build/link/output.hpp"

namespace cb::build::linking {
namespace {

constexpr std::uint8_t kLibraryBegin = 0xF0, kLibraryEnd = 0xF1;

std::string upper(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return out;
}

}  // namespace

Library::Library(std::string name, Bytes file, bool is_case_exact) : name_(std::move(name)), file_(std::move(file)), is_case_exact_(is_case_exact) {
    if (file_.size() < 10 || file_[0] != kLibraryBegin) throw Fault(fault::kBadObject, name_ + " is not a library that can be read");
    read_modules();
}

std::string Library::key(const std::string& symbol) const { return is_case_exact_ ? symbol : upper(symbol); }

// Goes through the modules, each at the beginning of a page, and notes what they define. (The dictionary behind them says it as well, but not in
// which of two spellings.)
void Library::read_modules() {
    const std::size_t page = number_at(file_, 1, 2) + 3;
    for (std::size_t at = page; at + 4 <= file_.size() && file_[at] != kLibraryEnd;) {
        const ByteView rest = ByteView(file_).subspan(at);
        const std::size_t size = omf_size(rest);
        if (size == 0) throw Fault(fault::kBadObject, std::format("{}: what stands at {:X}h is not a module", name_, at));
        const ObjectModule m = read_omf(rest.first(size), name_);
        for (const PublicName& p : m.publics)
            if (!p.is_local) defines_.try_emplace(key(p.name), modules_.size());
        for (const ImportedName& i : m.imports) defines_.try_emplace(key(i.name), modules_.size());
        for (const Alias& a : m.aliases) defines_.try_emplace(key(a.name), modules_.size());
        modules_.push_back({at, at + size});
        at = (at + size + page - 1) / page * page;
    }
}

std::optional<std::size_t> Library::find(const std::string& symbol) const {
    const auto at = defines_.find(key(symbol));
    return at == defines_.end() ? std::nullopt : std::optional(at->second);
}

ObjectModule Library::module(std::size_t number) const {
    const Extent& e = modules_.at(number);
    ObjectModule m = read_omf(ByteView(file_).subspan(e.begin, e.end - e.begin), name_);
    m.is_member = true;
    return m;
}

bool Libraries::add(const std::string& name) {
    const bool has_ending = !std::filesystem::path(name).extension().empty();
    const std::string file = has_ending ? name : name + ".lib";
    if (std::ranges::any_of(all_, [&](const Library& l) { return upper(l.name()) == upper(file); })) return true;
    auto bytes = read_(file);
    for (auto folder = folders_.begin(); !bytes && folder != folders_.end(); ++folder) bytes = read_(*folder + "/" + file);
    if (!bytes) return false;
    all_.emplace_back(file, std::move(*bytes), is_case_exact_);
    return true;
}

}  // namespace cb::build::linking
