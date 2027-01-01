#include "formats/rust_places.hpp"

#include <algorithm>
#include <cstring>
#include <optional>

namespace cb::formats::rust_places {

namespace {

template <class T>
T at(ByteView data, std::size_t offset) {
    T value;
    std::memcpy(&value, data.data() + offset, sizeof value);
    return value;
}

std::string_view rest_after(std::string_view file, std::string_view mark) {
    const std::size_t k = file.find(mark);
    return k == std::string_view::npos ? std::string_view() : file.substr(k + mark.size());
}

// What follows the registry's folder in the path of a library's file: "png-0.17.16/src/filter.rs".
std::string_view in_registry(std::string_view file) {
    for (const std::string_view mark : {std::string_view("/registry/src/"), std::string_view("index.crates.io-")}) {
        const std::string_view rest = rest_after(file, mark);
        const std::size_t slash = rest.find('/');
        if (slash != std::string_view::npos) return rest.substr(slash + 1);
    }
    return {};
}

std::string_view in_standard(std::string_view file) {
    const std::string_view rest = rest_after(file, "/rustlib/src/rust/library/");
    if (!rest.empty()) return rest;
    if (file.find("/rustc/") == std::string_view::npos) return {};
    return rest_after(file, "/library/");
}

}  // namespace

std::vector<Place> find(const pe::Image& image) {
    std::vector<Place> out;
    if (image.header().machine != pe::kMachineX64) return out;
    const std::uint64_t base = image.header().image_base;
    constexpr std::size_t kRecord = 24;   // the name's address and length, the line, the column
    for (const pe::Section& s : image.sections()) {
        const ByteView data = image.section_data(s);
        for (std::size_t k = 0; k + kRecord <= data.size(); k += 8) {
            const auto name = at<std::uint64_t>(data, k), length = at<std::uint64_t>(data, k + 8);
            if (length < 4 || length > 300 || name <= base || name - base > 0xFFFFFFFFu) continue;
            const auto line = at<std::uint32_t>(data, k + 16), column = at<std::uint32_t>(data, k + 20);
            if (line == 0 || line > 1'000'000 || column == 0 || column > 10'000) continue;
            const auto text = image.read_rva(name - base, static_cast<std::size_t>(length));
            if (!text || text->size() != length) continue;
            const std::string_view file(reinterpret_cast<const char*>(text->data()), text->size());
            if (!file.ends_with(".rs") || !std::ranges::all_of(file, [](char c) { return c >= ' ' && c != 0x7F; })) continue;
            out.push_back({base + s.virtual_address + k, std::string(file), line, column});
        }
    }
    std::ranges::sort(out, {}, &Place::address);
    return out;
}

Whose whose(std::string_view file) {
    std::string path(file);
    std::ranges::replace(path, '\\', '/');
    if (!in_standard(path).empty()) return Whose::Standard;
    return in_registry(path).empty() ? Whose::Program : Whose::Library;
}

std::string path_of(std::string_view file) {
    std::string path(file);
    std::ranges::replace(path, '\\', '/');
    std::string out;
    std::string_view rest = in_standard(path);
    if (!rest.empty()) {
        out = "standard";
    } else if (rest = in_registry(path); !rest.empty()) {
        out = "library";
    } else {
        rest = path;
    }
    std::vector<std::string> parts;
    for (std::size_t k = 0; k <= rest.size();) {
        const std::size_t end = std::min(rest.find('/', k), rest.size());
        std::string part(rest.substr(k, end - k));
        k = end + 1;
        for (char& c : part)
            if (std::string_view("<>:\"|?*").find(c) != std::string_view::npos) c = '_';
        if (part == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!part.empty() && part != ".") {
            parts.push_back(std::move(part));
        }
    }
    for (const std::string& part : parts) out += (out.empty() ? "" : "/") + part;
    return out;
}

std::map<std::uint32_t, Source> files_of(const pe::Image& image, const std::vector<Place>& places, const std::set<std::uint32_t>& starts) {
    std::map<std::uint32_t, Source> out;
    if (places.empty() || starts.empty()) return out;
    const std::uint64_t base = image.header().image_base;
    std::map<std::uint32_t, std::vector<const Place*>> named;
    for (const pe::Section& s : image.sections()) {
        if (!s.is_code()) continue;
        const ByteView code = image.section_data(s);
        for (std::size_t k = 0; k + 7 <= code.size(); ++k) {   // lea reg, [rip + d]
            if ((code[k] != 0x48 && code[k] != 0x4C) || code[k + 1] != 0x8D || (code[k + 2] & 0xC7) != 0x05) continue;
            const std::uint64_t to = base + s.virtual_address + k + 7 + static_cast<std::uint64_t>(static_cast<std::int64_t>(at<std::int32_t>(code, k + 3)));
            const auto place = std::ranges::lower_bound(places, to, {}, &Place::address);
            if (place == places.end() || place->address != to) continue;
            auto function = starts.upper_bound(static_cast<std::uint32_t>(s.virtual_address + k));
            if (function == starts.begin()) continue;
            named[*--function].push_back(&*place);
        }
    }
    for (const auto& [function, all] : named) {
        std::map<std::pair<Whose, std::string>, std::size_t> count;
        for (const Place* p : all) ++count[{whose(p->file), p->file}];
        const auto best = std::ranges::max_element(count, [](const auto& a, const auto& b) {
            if (a.first.first != b.first.first) return a.first.first > b.first.first;
            return a.second < b.second;
        });
        Source& source = out[function];
        source.file = best->first.second;
        for (const Place* p : all)
            if (p->file == source.file) source.places.push_back(*p);
        std::ranges::sort(source.places, {}, [](const Place& p) { return std::pair(p.line, p.column); });
    }
    return out;
}

}  // namespace cb::formats::rust_places
