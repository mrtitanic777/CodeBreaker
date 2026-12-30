#include "build/link/library.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <format>
#include <utility>

#include "build/link/coff_reader.hpp"
#include "build/link/fault.hpp"
#include "build/link/omf_reader.hpp"
#include "build/link/output.hpp"

namespace cb::build::linking {
namespace {

constexpr std::string_view kArchive = "!<arch>\n";
constexpr std::uint8_t kLibraryBegin = 0xF0, kLibraryEnd = 0xF1;

std::string upper(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return out;
}

}  // namespace

std::string plain_library_name(std::string_view path) {
    std::string name(path.substr(path.find_last_of("/\\:") + 1));
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (name.ends_with(".lib")) name.resize(name.size() - 4);
    return name;
}

std::string library_file_name(const std::string& name) { return std::filesystem::path(name).extension().empty() ? name + ".lib" : name; }

bool Library::is_one(ByteView file) { return as_text(file).starts_with(kArchive) || (!file.empty() && file[0] == kLibraryBegin); }

Library::Library(std::string name, Bytes file, bool is_case_exact) : name_(std::move(name)), file_(std::move(file)), is_case_exact_(is_case_exact) {
    is_archive_ = as_text(file_).starts_with(kArchive);
    if (is_archive_) {
        read_archive();
        return;
    }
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
        for (const ImportedName& i : m.imports)
            if (defines_.try_emplace(key(i.name), modules_.size()).second) imports_.emplace(key(i.name), modules_.size());
        for (const Alias& a : m.aliases) defines_.try_emplace(key(a.name), modules_.size());
        modules_.push_back({at, at + size, {}});
        at = (at + size + page - 1) / page * page;
    }
    read_extended_dictionary(page);
}

// It stands behind the dictionary: for each module its page and where its list is; a list is a count and so many places in this table.
void Library::read_extended_dictionary(std::size_t page) {
    constexpr std::uint8_t kExtendedDictionary = 0xF2;
    constexpr std::size_t kBlock = 512, kHead = 5, kEntry = 4;
    const std::size_t begin = number_at(file_, 3, 4) + number_at(file_, 7, 2) * kBlock;
    if (begin + kHead > file_.size() || file_[begin] != kExtendedDictionary) return;
    const ByteView table = ByteView(file_).subspan(begin + kHead);
    const auto word = [&](std::size_t at) { return at + 2 <= table.size() ? std::optional<std::size_t>(number_at(table, at, 2)) : std::nullopt; };
    std::map<std::size_t, std::size_t> module_at;
    for (std::size_t m = 0; m < modules_.size(); ++m) module_at.emplace(modules_[m].begin / page, m);

    const std::size_t count = number_at(file_, begin + 3, 2);
    std::vector<std::optional<std::size_t>> module(count);              // which one each entry is for
    for (std::size_t i = 0; i < count; ++i)
        if (const auto at = word(i * kEntry); at && module_at.contains(*at)) module[i] = module_at.at(*at);
    needs_.resize(modules_.size());
    for (std::size_t i = 0; i < count; ++i) {
        const auto list = word(i * kEntry + 2);
        if (!module[i] || !list) continue;
        const std::size_t size = word(*list).value_or(0);
        for (std::size_t k = 1; k <= size; ++k)
            if (const auto other = word(*list + 2 * k); other && *other < count && module[*other]) needs_[*module[i]].push_back(*module[*other]);
    }
}

std::vector<std::size_t> Library::needs(std::size_t number) const { return needs_.empty() ? std::vector<std::size_t>() : needs_.at(number); }

// An archive has members, each with a head of texts. The first lists the names that the others define, with the place of the member for each; one
// may have the long names of members.
void Library::read_archive() {
    constexpr std::size_t kHead = 60, kNameSize = 16, kSizeAt = 48, kSizeSize = 10;
    const auto damaged = [&](std::size_t at) { return Fault(fault::kBadObject, std::format("{}: what stands at {:X}h is not a member", name_, at)); };
    const std::string_view text = as_text(file_);
    const auto number = [&](std::string_view digits) {
        std::size_t v = 0;
        std::from_chars(digits.data(), digits.data() + digits.size(), v);
        return v;
    };
    std::map<std::size_t, std::size_t> member_at;
    std::string_view long_names;
    ByteView index;
    for (std::size_t at = kArchive.size(); at + kHead <= file_.size();) {
        const std::string_view head = text.substr(at, kHead);
        const std::size_t begin = at + kHead, size = number(head.substr(kSizeAt, kSizeSize));
        if (!head.ends_with("`\n") || size > file_.size() - begin) throw damaged(at);
        std::string name(head.substr(0, head.substr(0, kNameSize).find_last_not_of(' ') + 1));
        if (name == "/") {
            if (index.empty()) index = ByteView(file_).subspan(begin, size);
        } else if (name == "//") {
            long_names = text.substr(begin, size);
        } else {
            if (name.starts_with('/')) {
                name = long_names.substr(std::min(number(std::string_view(name).substr(1)), long_names.size()));
                name.resize(std::min(name.find_first_of(std::string_view("\0\n", 2)), name.size()));
            }
            if (name.ends_with('/')) name.pop_back();
            member_at.emplace(at, modules_.size());
            modules_.push_back({begin, begin + size, std::move(name)});
        }
        at = begin + size + size % 2;
    }
    // (its numbers have the high byte first)
    const auto big = [&](std::size_t at) {
        std::size_t v = 0;
        for (std::size_t i = 0; i < 4; ++i) v = v << 8 | index[at + i];
        return v;
    };
    if (index.size() < 4) return;
    if (big(0) > (index.size() - 4) / 4) throw damaged(kArchive.size());
    std::string_view names = as_text(index).substr(4 + 4 * big(0));
    for (std::size_t i = 0; i < big(0) && !names.empty(); ++i) {
        const std::string_view name = names.substr(0, names.find('\0'));
        names.remove_prefix(std::min(name.size() + 1, names.size()));
        const auto member = member_at.find(big(4 + 4 * i));
        if (member == member_at.end()) throw damaged(big(4 + 4 * i));
        defines_.try_emplace(key(std::string(name)), member->second);
    }
}

std::optional<std::size_t> Library::find(const std::string& symbol) const {
    const auto at = defines_.find(key(symbol));
    return at == defines_.end() ? std::nullopt : std::optional(at->second);
}

std::optional<std::size_t> Library::find_import(const std::string& symbol) const {
    const auto at = imports_.find(key(symbol));
    return at == imports_.end() ? std::nullopt : std::optional(at->second);
}

ObjectModule Library::module(std::size_t number) const {
    const Extent& e = modules_.at(number);
    const ByteView bytes = ByteView(file_).subspan(e.begin, e.end - e.begin);
    ObjectModule m = (is_archive_ ? is_coff_member(bytes) : is_coff(bytes)) ? read_coff(bytes, name_) : read_omf(bytes, name_);
    if (is_archive_) m.name = e.name;
    m.is_member = true;
    return m;
}

bool Libraries::add(const std::string& name) {
    const std::string file = library_file_name(name);
    if (std::ranges::any_of(all_, [&](const Library& l) { return upper(l.name()) == upper(file); })) return true;
    auto bytes = read_(file);
    std::string path = file;
    for (auto folder = folders_.begin(); !bytes && folder != folders_.end(); ++folder) {
        bytes = read_(*folder + "/" + file);
        path = *folder + (folder->ends_with('/') || folder->ends_with('\\') ? "" : "\\") + file;
    }
    if (!bytes) return false;
    paths_.push_back(std::move(path));
    all_.emplace_back(file, std::move(*bytes), is_case_exact_);
    return true;
}

}  // namespace cb::build::linking
