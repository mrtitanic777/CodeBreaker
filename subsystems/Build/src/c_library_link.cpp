// c_library_link.cpp -- see c_library_link.hpp.
#include "c_library_link.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <iterator>
#include <string_view>

#include "build/own_tools.hpp"
#include "core/error.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "toolchain/scratch.hpp"

namespace cb::build::c_library {

namespace {

// An object (COFF, i386) with nothing in it: a library must have one. Its header, and the length of no names.
constexpr std::uint8_t kNothing[] = {0x4c, 0x01, 0, 0, 0, 0, 0, 0, 20, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 0, 0};

}  // namespace

bool stands_in_for(std::string_view library) {
    constexpr std::string_view kLibraries[] = {"libc.lib", "libcd.lib", "libcmt.lib", "libcmtd.lib", "msvcrt.lib", "msvcrtd.lib", "oldnames.lib"};
    return std::ranges::find(kLibraries, text::lower(library)) != std::end(kLibraries);
}

bool LibraryForLink::add(const std::string& said) {
    static const Regex no_library(R"re(LNK1104: cannot open file "([^"]+)")re"), no_symbol(R"re(LNK2001: unresolved external symbol "([^"]+)")re");
    bool any = false;
    std::set<std::string> asked;
    for (const std::string_view line : text::lines(said)) {
        if (const auto m = no_library.search(line)) {
            std::string name = text::lower(std::string(m->group(1)));
            if (name.find('.') == std::string::npos) name += ".lib";              // (as an object may ask for it)
            if (!stands_in_for(name) || !libraries_.insert(name).second) continue;
            if (!place_) {
                place_.emplace("link", toolchain::scratch_dir(std::array{std::string_view("clib")}));     // (what a killed run leaves there, the next one deletes)
                first_ = name;
            }
            write(name, {});
            any = true;
        } else if (const auto s = no_symbol.search(line); s && is_used()) {
            if (std::string name(s->group(1)); symbols_.insert(name).second) asked.insert(std::move(name));
        }
    }
    if (asked.empty()) return any;
    std::vector<Bytes> made;
    for (const Object& o : objects_) made.push_back(o.bytes);
    std::vector<Object> more = needed(made, asked, System::Win32);
    // The program has a C library, only the older names are missing: the rest of ours stays out, or there would be two heaps.
    if (libraries_ == std::set<std::string>{"oldnames.lib"}) std::erase_if(more, [](const Object& o) { return o.source.find('/') != std::string::npos && !o.source.starts_with("old_names/"); });
    if (more.empty()) return any;
    std::ranges::move(more, std::back_inserter(objects_));
    write(first_, objects_);
    return true;
}

void LibraryForLink::write(const std::string& library, const std::vector<Object>& objects) const {
    // (a folder of its own for the objects, whose names say nothing here)
    const fs::ScopedTempDir parts("objects", place_->path());
    std::vector<std::string> words = {"/nologo", "/machine:ix86", "/out:" + fs::to_text(std::filesystem::path("..") / library)};
    const auto add = [&](ByteView bytes) {
        words.push_back(std::format("{}.obj", words.size()));
        fs::write_file(parts.path() / words.back(), bytes);
    };
    for (const Object& o : objects) add(o.bytes);
    if (objects.empty()) add(kNothing);
    const ToolOutcome done = own_tools::run(own_tools::Tool::Librarian, Processor::i386, words, parts.path(), {});
    if (done.exit_code != 0) throw Error("CodeBreaker's C library cannot be put together: " + done.out + done.err);
}

}  // namespace cb::build::c_library
