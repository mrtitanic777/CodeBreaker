// c_library.cpp -- see c_library.hpp.
#include "build/c_library.hpp"

#include <format>
#include <map>
#include <string_view>
#include <utility>

#include "base/config.hpp"
#include "base/shipped.hpp"
#include "build/own_tools.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "formats/omf.hpp"
#include "symbols/libraries/coff.hpp"

namespace cb::build::c_library {

namespace {

namespace stdfs = std::filesystem;

stdfs::path folder() { return config::current().config_root() / "clib"; }

// The names in a source's first line, from "/*" to the colon.
std::vector<std::string> names_in_front(std::string_view text) {
    std::string_view line = text.substr(0, text.find_first_of("\r\n"));
    line = line.substr(0, line.find(':'));
    std::vector<std::string> out;
    while (!line.empty()) {
        const std::string_view word = line.substr(0, line.find(' '));
        if (!word.empty() && word != "/*") out.emplace_back(word);
        line.remove_prefix(std::min(word.size() + 1, line.size()));
    }
    return out;
}

std::vector<Source> read_sources(const stdfs::path& system) {
    const stdfs::path root = folder() / "source";
    std::vector<Source> out;
    for (const stdfs::path& file : fs::files_in(root, true)) {
        const stdfs::path name = file.lexically_relative(root);
        if (file.extension() != ".c" || (*name.begin() == "system" && name.parent_path() != stdfs::path("system") / system)) continue;
        out.push_back({name.generic_string(), names_in_front(fs::read_text(file))});
    }
    return out;
}

bool is_coff(ByteView object) { return object.size() > 2 && object[0] == 0x4c && object[1] == 0x01; }

std::pair<std::set<std::string>, std::set<std::string>> names_of(ByteView object) {
    if (!is_coff(object)) return formats::omf::names_of(object);
    constexpr std::uint8_t kExternal = 2;
    std::pair<std::set<std::string>, std::set<std::string>> out;
    const auto parsed = symbols::libraries::coff::Object::parse(object);
    for (const auto& symbol : parsed.symbols())
        if (symbol && symbol->cls == kExternal) (symbol->sec == 0 && symbol->value == 0 ? out.second : out.first).insert(symbol->name);      // (with a value: a common one)
    return out;
}

}  // namespace

stdfs::path include_folder() { return shipped::on_disk(folder() / "include"); }

std::vector<File> headers() {
    const stdfs::path root = folder() / "include";
    std::vector<File> out;
    for (const stdfs::path& file : fs::files_in(root, true)) out.push_back({file.lexically_relative(root).generic_string(), fs::read_text(file)});
    return out;
}

const std::vector<Source>& sources(System system) {
    switch (system) {
    case System::Win32: break;
    }
    static const std::vector<Source> win32 = read_sources("win32");
    return win32;
}

std::set<std::string> missing(std::span<const Bytes> objects) {
    std::set<std::string> held, wanted;
    for (const Bytes& object : objects) {
        auto [publics, externals] = names_of(object);
        held.merge(publics);
        wanted.merge(externals);
    }
    std::erase_if(wanted, [&](const std::string& name) { return held.contains(name); });
    return wanted;
}

std::vector<Object> needed(std::span<const Bytes> program, const std::set<std::string>& also, System system) {
    const std::vector<Source>& all = sources(system);
    std::map<std::string, std::size_t, std::less<>> source_of;
    for (std::size_t i = 0; i < all.size(); ++i)
        for (const std::string& name : all[i].gives) source_of.emplace("_" + name, i);

    const stdfs::path root = shipped::on_disk(folder() / "source");
    const fs::ScopedTempDir place("cb-clib");
    std::vector<Object> out;
    std::vector<Bytes> made(program.begin(), program.end());
    std::set<std::size_t> taken;
    std::set<std::string> wanted = missing(made);
    wanted.insert(also.begin(), also.end());
    for (; !wanted.empty(); wanted = missing(made)) {
        std::vector<std::size_t> round;
        for (const std::string& name : wanted)
            if (const auto found = source_of.find(name); found != source_of.end() && taken.insert(found->second).second) round.push_back(found->second);
        if (round.empty()) break;
        std::vector<std::string> words = {"/nologo", "/c", "/O1", "/W3", "/Zl"};
        for (const std::size_t i : round) words.push_back(fs::to_text((root / all[i].name).make_preferred()));
        const ToolOutcome done = own_tools::run(own_tools::Tool::Compiler, Processor::i386, words, place.path(), {{"INCLUDE", fs::to_text(include_folder())}});
        if (done.exit_code != 0) throw Error(std::format("CodeBreaker's C library does not compile:\n{}", done.out));
        for (const std::size_t i : round) {
            made.push_back(fs::read_file(place.path() / stdfs::path(all[i].name).filename().replace_extension(".obj")));
            out.push_back({all[i].name, made.back()});
        }
    }
    return out;
}

}  // namespace cb::build::c_library
