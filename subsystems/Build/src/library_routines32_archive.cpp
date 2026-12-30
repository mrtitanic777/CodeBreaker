// The routines as a library for a linker that takes Microsoft's objects of 32 bits: an archive with a member for each, so that a program gets those it calls.
#include <cstdint>
#include <format>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "build/library_routines32.hpp"

namespace cb::build {

namespace {

constexpr std::string_view kMagic = "!<arch>\n";
constexpr std::size_t kHead = 60;      // of a member, all of it text

std::size_t even(std::size_t size) { return size + size % 2; }

void put(Bytes& to, std::string_view text) { to.insert(to.end(), text.begin(), text.end()); }
void put_high_first(Bytes& to, std::size_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) to.push_back(static_cast<std::uint8_t>(v >> shift));
}
void put_member(Bytes& to, std::string_view name, const Bytes& bytes) {
    // the name, then the time, two owners, the rights and the size
    put(to, std::format("{:<16}{:<12}{:<12}{:<8}{:<10}`\n", name, 0, "", 0, bytes.size()));
    to.insert(to.end(), bytes.begin(), bytes.end());
    if (bytes.size() % 2 != 0) to.push_back('\n');
}

}  // namespace

Bytes library_routines32_archive(const std::set<std::string>& names) {
    std::vector<Bytes> objects;
    std::size_t size_of_names = 0;
    for (const std::string& name : names) {
        objects.push_back(library_routines32_object({name}, ObjectForm::Coff));
        size_of_names += name.size() + 1;
    }
    // The index: how many names, the place of the member that has each, the names.
    Bytes index;
    put_high_first(index, names.size());
    std::size_t place = kMagic.size() + kHead + even(4 + 4 * names.size() + size_of_names);
    for (const Bytes& object : objects) {
        put_high_first(index, place);
        place += kHead + even(object.size());
    }
    for (const std::string& name : names) {
        put(index, name);
        index.push_back(0);
    }
    Bytes out;
    put(out, kMagic);
    put_member(out, "/", index);
    for (std::size_t i = 0; i < objects.size(); ++i) put_member(out, std::format("routine{}.obj/", i), objects[i]);
    return out;
}

}  // namespace cb::build
