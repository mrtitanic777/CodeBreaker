// c_library.cpp -- see c_library.hpp.
#include "build/c_library.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <future>
#include <iterator>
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
#include "toolchain/scratch.hpp"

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

// How a COFF symbol is stored.
constexpr std::uint8_t kExternal = 2, kWeak = 105;

// Older names of variables. A function can pass on, a variable cannot: these are a second name for the same place.
constexpr std::pair<std::string_view, std::string_view> kSecondNames[] = {       // (as the linker sees them)
    {"_environ", "__environ"}, {"_daylight", "__daylight"}, {"_timezone", "__timezone"}, {"_tzname", "__tzname"}};

// How a program made for the DLL of the C library (/MD) asks for a function or variable of it: for the address, under this name.
constexpr std::string_view kAddress = "__imp_";

// What compiled code reads of a thread, as fs:[this]: the innermost function with a __try, and the list of the thread's own variables.
// They are no places in the program but numbers, which C cannot name.
constexpr std::pair<std::string_view, std::uint32_t> kNumbers[] = {{"__except_list", 0}, {"__tls_array", 0x2C}};

// A small object (COFF) for i386, put together by hand.
class SmallObject {
public:
    // A word: the address of a symbol (by its number).
    void place(std::uint32_t address_of) {
        put(section_, 0, 4);
        put(relocation_, 0, 4);
        put(relocation_, address_of, 4);
        put(relocation_, kDir32, 2);
    }
    static constexpr int kElsewhere = 0, kHere = 1, kNumber = -1;        // the section: none, that of the words, none as the value is all there is
    std::uint32_t symbol(std::string_view text, std::uint8_t storage, int section = kElsewhere, std::uint32_t value = 0) {
        put(symbols_, 0, 4);
        put(symbols_, static_cast<std::uint32_t>(4 + names_.size()), 4);
        names_.append(text).push_back('\0');
        put(symbols_, value, 4);
        put(symbols_, static_cast<std::uint32_t>(section), 2);
        put(symbols_, 0, 2);
        put(symbols_, storage, 1);
        put(symbols_, storage == kWeak ? 1 : 0, 1);
        return count_++;
    }
    // The record behind a weak symbol: if nothing has its name, it is that other one.
    void otherwise(std::uint32_t other) {
        put(symbols_, other, 4);
        put(symbols_, kAlias, 4);
        put(symbols_, 0, 10);
        ++count_;
    }
    Bytes bytes() const {
        constexpr std::uint32_t kHeader = 20, kSection = 40, kMachine = 0x14c, kData = 0xC0300040;   // (read and written, on words)
        const bool has_section = !section_.empty();
        const auto size = static_cast<std::uint32_t>(section_.size()), relocations = static_cast<std::uint32_t>(relocation_.size());
        const std::uint32_t start = kHeader + (has_section ? kSection : 0);
        Bytes out;
        put(out, kMachine, 2);
        put(out, has_section ? 1 : 0, 2);
        put(out, 0, 4);                                  // no time
        put(out, start + size + relocations, 4);
        put(out, count_, 4);
        put(out, 0, 4);
        if (has_section) {
            constexpr std::string_view kName = ".data";
            out.insert(out.end(), kName.begin(), kName.end());
            put(out, 0, static_cast<int>(8 - kName.size()));
            put(out, 0, 4);
            put(out, 0, 4);
            put(out, size, 4);
            put(out, start, 4);
            put(out, start + size, 4);
            put(out, 0, 4);
            put(out, 1, 2);
            put(out, 0, 2);
            put(out, kData, 4);
        }
        for (const Bytes* part : {&section_, &relocation_, &symbols_}) out.insert(out.end(), part->begin(), part->end());
        put(out, static_cast<std::uint32_t>(4 + names_.size()), 4);
        out.insert(out.end(), names_.begin(), names_.end());
        return out;
    }

private:
    static constexpr std::uint32_t kAlias = 3;           // (IMAGE_WEAK_EXTERN_SEARCH_ALIAS)
    static constexpr std::uint32_t kDir32 = 6;           // (IMAGE_REL_I386_DIR32)
    static void put(Bytes& to, std::uint32_t value, int size) {
        for (int i = 0; i < size; ++i) to.push_back(i < 4 ? static_cast<std::uint8_t>(value >> 8 * i) : std::uint8_t{0});
    }
    Bytes section_, relocation_, symbols_;
    std::string names_;
    std::uint32_t count_ = 0;
};

// If nothing else has `name`, it is `other`.
Bytes second_name(std::string_view name, std::string_view other) {
    SmallObject o;
    const std::uint32_t weak = o.symbol(name, kWeak);
    o.otherwise(weak + 2);                               // (the one that comes next)
    o.symbol(other, kExternal);
    return o.bytes();
}

// `name` is a word with the address of `other`.
Bytes address_of(std::string_view name, std::string_view other) {
    SmallObject o;
    o.symbol(name, kExternal, SmallObject::kHere);
    o.place(o.symbol(other, kExternal));
    return o.bytes();
}

Bytes number(std::string_view name, std::uint32_t value) {
    SmallObject o;
    o.symbol(name, kExternal, SmallObject::kNumber, value);
    return o.bytes();
}

bool is_coff(ByteView object) { return object.size() > 2 && object[0] == 0x4c && object[1] == 0x01; }

std::pair<std::set<std::string>, std::set<std::string>> names_of(ByteView object) {
    if (!is_coff(object)) return formats::omf::names_of(object);
    std::pair<std::set<std::string>, std::set<std::string>> out;
    const auto parsed = symbols::libraries::coff::Object::parse(object);
    for (const auto& symbol : parsed.symbols()) {
        if (!symbol) continue;
        if (symbol->cls == kWeak) out.first.insert(symbol->name);           // (it has another to take)
        else if (symbol->cls == kExternal) (symbol->sec == 0 && symbol->value == 0 ? out.second : out.first).insert(symbol->name);      // (with a value: a common one)
    }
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

namespace {

// Compiles the sources into the folder. Two threads share them, which takes a little more than half the time.
void compile(const std::vector<std::string>& files, const stdfs::path& to) {
    const auto every_second = [&](std::size_t first) {
        std::vector<std::string> words = {"/nologo", "/c", "/O1", "/W3", "/Zl"};
        for (std::size_t i = first; i < files.size(); i += 2) words.push_back(files[i]);
        const ToolOutcome done = own_tools::run(own_tools::Tool::Compiler, Processor::i386, words, to, {{"INCLUDE", fs::to_text(include_folder())}});
        if (done.exit_code != 0) throw Error(std::format("CodeBreaker's C library does not compile:\n{}", done.out));
    };
    // (it is waited for when this half throws, too: the folder must not go before)
    std::future<void> other;
    if (files.size() > 1) other = std::async(std::launch::async, every_second, 1);
    every_second(0);
    if (other.valid()) other.get();
}

}  // namespace

std::vector<Object> needed(std::span<const Bytes> program, const std::set<std::string>& also, System system) {
    const std::vector<Source>& all = sources(system);
    std::map<std::string, std::size_t, std::less<>> source_of;
    for (std::size_t i = 0; i < all.size(); ++i)
        for (const std::string& name : all[i].gives) source_of.emplace("_" + name, i);

    const stdfs::path root = shipped::on_disk(folder() / "source");
    const fs::ScopedTempDir place("library", toolchain::scratch_dir(std::array{std::string_view("clib")}));
    std::vector<Object> out;
    std::vector<Bytes> made(program.begin(), program.end());
    std::set<std::size_t> taken;
    std::set<std::string> named;
    const auto add = [&](const std::string& name, std::string_view other, Bytes bytes) {
        made.push_back(bytes);
        out.push_back({name, std::move(bytes)});
        named.insert(name);
        return std::string(other);
    };
    std::set<std::string> wanted = missing(made);
    wanted.insert(also.begin(), also.end());
    for (; !wanted.empty(); wanted = missing(made)) {
        std::vector<std::size_t> round;
        std::set<std::string> others;
        for (const std::string& name : wanted) {
            if (named.contains(name) || !name.starts_with(kAddress)) continue;
            const std::string other = name.substr(kAddress.size());
            if (source_of.contains(other) || std::ranges::find(kSecondNames, other, &std::pair<std::string_view, std::string_view>::first) != std::end(kSecondNames))
                others.insert(add(name, other, address_of(name, other)));
        }
        wanted.merge(others);
        for (const auto& [name, other] : kSecondNames)
            if (wanted.contains(std::string(name)) && !named.contains(std::string(name))) wanted.insert(add(std::string(name), other, second_name(name, other)));
        for (const auto& [name, value] : kNumbers)
            if (wanted.contains(std::string(name)) && !named.contains(std::string(name))) add(std::string(name), {}, number(name, value));
        for (const std::string& name : wanted)
            if (const auto found = source_of.find(name); found != source_of.end() && taken.insert(found->second).second) round.push_back(found->second);
        if (round.empty()) break;
        std::vector<std::string> files;
        for (const std::size_t i : round) files.push_back(fs::to_text((root / all[i].name).make_preferred()));
        compile(files, place.path());
        for (const std::size_t i : round) {
            made.push_back(fs::read_file(place.path() / stdfs::path(all[i].name).filename().replace_extension(".obj")));
            out.push_back({all[i].name, made.back()});
        }
    }
    return out;
}

}  // namespace cb::build::c_library
