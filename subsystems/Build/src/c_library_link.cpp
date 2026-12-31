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

// The same for i86 (OMF): its name, and its end.
constexpr std::uint8_t kNothing16[] = {0x80, 2, 0, 0, 0x7E, 0x8A, 2, 0, 0, 0x74};

}  // namespace

bool stands_in_for(std::string_view library, Processor processor) {
    if (processor == Processor::i86) {
        static const Regex known(R"re(^([smcl]libc[e7a]w?|[smcl]dllc[e7a]w|oldnames)\.lib$)re");
        return known.search(text::lower(library)).has_value();
    }
    constexpr std::string_view kLibraries[] = {"libc.lib", "libcd.lib", "libcmt.lib", "libcmtd.lib", "msvcrt.lib", "msvcrtd.lib", "oldnames.lib"};
    return std::ranges::find(kLibraries, text::lower(library)) != std::end(kLibraries);
}

bool LibraryForLink::add(const std::string& said) {
    static const Regex no_library32(R"re(LNK1104: cannot open file "([^"]+)")re"), no_symbol32(R"re(LNK2001: unresolved external symbol "([^"]+)")re");
    static const Regex no_library16(R"re(L4051: (.+) : cannot find library)re"), no_symbol16(R"re(L2029: '([^']+)' : unresolved external)re");
    static const Regex no_export16(R"re(L2022: (\S+) : export undefined)re");      // (WEP, which the .def file of a DLL exports)
    const bool is_16 = processor_ == Processor::i86;
    const Regex &no_library = is_16 ? no_library16 : no_library32, &no_symbol = is_16 ? no_symbol16 : no_symbol32;
    std::set<std::string> libraries, symbols;
    for (const std::string_view line : text::lines(said)) {
        if (const auto m = no_library.search(line)) {
            libraries.insert(std::string(m->group(1)));
            continue;
        }
        auto s = no_symbol.search(line);
        if (!s && is_16) s = no_export16.search(line);
        if (s) symbols.insert(std::string(s->group(1)));
    }
    return add(libraries, symbols);
}

bool LibraryForLink::add(const std::set<std::string>& libraries, const std::set<std::string>& symbols) {
    bool any = false;
    for (std::string name : libraries) {
        name = text::lower(name);
        if (name.find('.') == std::string::npos) name += ".lib";              // (as an object may ask for it)
        if (!stands_in_for(name, processor_) || !libraries_.insert(name).second) continue;
        if (!place_) {
            place_.emplace("link", toolchain::scratch_dir(std::array{std::string_view("clib")}));     // (what a killed run leaves there, the next one deletes)
            first_ = name;
        }
        write(name, {});
        any = true;
    }
    if (!is_used()) return any;
    std::set<std::string> asked;
    for (const std::string& name : symbols)
        if (symbols_.insert(name).second) asked.insert(name);
    if (asked.empty()) return any;
    std::vector<Bytes> made;
    for (const Object& o : objects_) made.push_back(o.bytes);
    std::vector<Object> more = needed(made, asked, target());
    // The program has a C library, only the older names are missing: the rest of ours stays out, or there would be two heaps.
    if (libraries_ == std::set<std::string>{"oldnames.lib"}) std::erase_if(more, [](const Object& o) { return o.source.find('/') != std::string::npos && !o.source.starts_with("old_names/"); });
    if (more.empty()) return any;
    std::ranges::move(more, std::back_inserter(objects_));
    write(first_, objects_);
    return true;
}

// In 16 bits the library's name begins with the letter of the memory model.
Target LibraryForLink::target() const {
    if (processor_ != Processor::i86) return System::Win32;
    const auto named = std::ranges::find_if(libraries_, [](const std::string& name) { return name != "oldnames.lib"; });
    if (named == libraries_.end()) return system_.value_or(System::Dos);
    const System system = system_ ? *system_ : !named->ends_with("w.lib") ? System::Dos : named->substr(1).starts_with("dll") ? System::Windows16Library : System::Windows16;
    return {system, text::upper(*named).front()};
}

void LibraryForLink::write(const std::string& library, const std::vector<Object>& objects) const {
    // (a folder of its own for the objects, whose names say nothing here)
    const fs::ScopedTempDir parts("objects", place_->path());
    const bool is_16 = processor_ == Processor::i86;
    const std::string to = fs::to_text(std::filesystem::path("..") / library);
    std::vector<std::string> files;
    const auto add = [&](ByteView bytes) {
        files.push_back(std::format("{}.obj", files.size()));
        fs::write_file(parts.path() / files.back(), bytes);
    };
    for (const Object& o : objects) add(o.bytes);
    if (objects.empty()) add(is_16 ? ByteView(kNothing16) : ByteView(kNothing));
    std::vector<std::string> words = {"/nologo"};
    if (is_16) {
        std::error_code error;
        std::filesystem::remove(place_->path() / library, error);         // (the librarian would add to it)
        words.push_back(text::replace_all(to, "/", "\\"));               // (a slash begins an option)
        for (const std::string& file : files) words.push_back("+" + file);
        words.back() += ";";
    } else {
        words.insert(words.end(), {"/machine:ix86", "/out:" + to});
        words.insert(words.end(), files.begin(), files.end());
    }
    const ToolOutcome done = own_tools::run(own_tools::Tool::Librarian, processor_, words, parts.path(), {});
    if (done.exit_code != 0) throw Error("CodeBreaker's C library cannot be put together: " + done.out + done.err);
}

}  // namespace cb::build::c_library
