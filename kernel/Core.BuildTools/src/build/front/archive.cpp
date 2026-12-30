#include "build/front/archive.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <map>
#include <utility>

namespace cb::build::front {
namespace {

using Bytes = std::vector<std::uint8_t>;

constexpr std::string_view kMagic = "!<arch>\n";
constexpr std::size_t kHeader = 60;
constexpr std::size_t kShortName = 15;      // (with its / it fills the field)

std::size_t even(std::size_t n) { return n + n % 2; }

void put(Bytes& to, std::uint32_t v, int size) {
    for (int i = 0; i < size; ++i) to.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}
void put(Bytes& to, std::string_view text) { to.insert(to.end(), text.begin(), text.end()); }
void put_high_first(Bytes& to, std::uint32_t v) {
    for (int i = 24; i >= 0; i -= 8) to.push_back(static_cast<std::uint8_t>(v >> i));
}

void put_member(Bytes& to, std::string name, const Bytes& bytes, const std::string& mode = "0") {
    const auto field = [&](std::string s, std::size_t size) {
        s.resize(size, ' ');
        put(to, s);
    };
    if (to.size() % 2 != 0) to.push_back('\n');
    field(std::move(name), 16);
    field("0", 12);
    field("", 12);
    field(mode, 8);
    field(std::to_string(bytes.size()), 10);
    put(to, "`\n");
    to.insert(to.end(), bytes.begin(), bytes.end());
}

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\0')) s.remove_suffix(1);
    return s;
}
std::optional<std::size_t> number_in(std::string_view s) {
    s = trimmed(s);
    std::size_t v = 0;
    const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (error != std::errc() || end != s.data() + s.size()) return std::nullopt;
    return v;
}

}  // namespace

std::vector<std::uint8_t> make_archive(const std::vector<ArchiveMember>& members, const std::vector<std::size_t>& order) {
    std::vector<std::pair<std::string, std::size_t>> names;
    std::size_t size_of_names = 0;
    Bytes long_names;
    std::map<std::string, std::size_t> place_of_name;
    for (std::size_t k = 0; k < members.size(); ++k) {
        const std::size_t i = order.empty() ? k : order[k];
        for (const std::string& n : members[i].symbols) {
            names.emplace_back(n, i);
            size_of_names += n.size() + 1;
        }
        if (members[i].name.size() > kShortName && place_of_name.try_emplace(members[i].name, long_names.size()).second) {
            put(long_names, members[i].name);
            long_names.push_back(0);
        }
    }
    const std::size_t first = 4 + 4 * names.size() + size_of_names, second = 8 + 4 * members.size() + 2 * names.size() + size_of_names;
    std::size_t at = kMagic.size() + kHeader + even(first) + kHeader + even(second) + (long_names.empty() ? 0 : kHeader + even(long_names.size()));
    std::vector<std::uint32_t> places;
    for (const ArchiveMember& m : members) {
        places.push_back(static_cast<std::uint32_t>(at));
        at += kHeader + even(m.bytes.size());
    }
    // Two indexes stand first: by the members' order with the high byte first, and by the names' order with the low byte first.
    Bytes by_member, by_name;
    put_high_first(by_member, static_cast<std::uint32_t>(names.size()));
    for (const auto& [name, member] : names) put_high_first(by_member, places[member]);
    const auto put_names = [&](Bytes& to) {
        for (const auto& [name, member] : names) {
            put(to, name);
            to.push_back(0);
        }
    };
    put_names(by_member);
    std::ranges::sort(names);
    put(by_name, static_cast<std::uint32_t>(places.size()), 4);
    for (const std::uint32_t p : places) put(by_name, p, 4);
    put(by_name, static_cast<std::uint32_t>(names.size()), 4);
    for (const auto& [name, member] : names) put(by_name, static_cast<std::uint32_t>(member + 1), 2);
    put_names(by_name);

    Bytes out;
    put(out, kMagic);
    put_member(out, "/", by_member);
    put_member(out, "/", by_name);
    if (!long_names.empty()) put_member(out, "//", long_names);
    for (const ArchiveMember& m : members) {
        const auto place = place_of_name.find(m.name);
        put_member(out, place == place_of_name.end() ? m.name + "/" : "/" + std::to_string(place->second), m.bytes, m.mode);
    }
    return out;
}

std::optional<std::vector<ArchiveMember>> read_archive(std::string_view file) {
    if (!file.starts_with(kMagic)) return std::nullopt;
    std::vector<ArchiveMember> out;
    std::string_view long_names;
    for (std::size_t at = kMagic.size(); at + kHeader <= file.size();) {
        const std::string_view header = file.substr(at, kHeader);
        const auto size = number_in(header.substr(48, 10));
        if (!size || *size > file.size() - at - kHeader) return std::nullopt;
        const std::string_view bytes = file.substr(at + kHeader, *size), name = trimmed(header.substr(0, 16));
        at += kHeader + even(*size);
        if (name == "/") continue;
        if (name == "//") {
            long_names = bytes;
            continue;
        }
        ArchiveMember m;
        if (name.starts_with('/')) {
            const auto place = number_in(name.substr(1));
            if (!place || *place >= long_names.size()) return std::nullopt;
            const std::string_view rest = long_names.substr(*place);
            m.name = rest.substr(0, rest.find_first_of(std::string_view("\0\n", 2)));
        } else {
            m.name = name.substr(0, name.rfind('/'));
        }
        m.mode = trimmed(header.substr(40, 8));
        m.bytes.assign(bytes.begin(), bytes.end());
        out.push_back(std::move(m));
    }
    return out;
}

}  // namespace cb::build::front
