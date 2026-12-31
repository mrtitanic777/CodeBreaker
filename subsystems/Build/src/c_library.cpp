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
#include "build/long_routines16.hpp"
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
        if (!word.empty() && word != "/*" && word != ";") out.emplace_back(word);
        line.remove_prefix(std::min(word.size() + 1, line.size()));
    }
    return out;
}

// What a system has: the folder of its name, and for DOS the one of what it shares with 16-bit Windows. An assembler source's first line begins with a semicolon.
std::vector<Source> read_sources(const std::set<stdfs::path>& systems) {
    const stdfs::path root = folder() / "source";
    std::vector<Source> out;
    for (const stdfs::path& file : fs::files_in(root, true)) {
        const stdfs::path name = file.lexically_relative(root);
        const bool is_assembler = file.extension() == ".asm";
        if (!is_assembler && file.extension() != ".c") continue;
        if (*name.begin() == "system" && !systems.contains(*std::next(name.begin()))) continue;
        // (what compiled code calls for is made elsewhere in 16 bits, and there are no functions for characters of two bytes)
        if ((*name.begin() == "compiler" || *name.begin() == "wide" || *name.begin() == "multibyte") && !systems.contains("win32")) continue;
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

// In 16 bits: how far apart the segments of 64 KB of a huge object are, and what the linker adds to a floating instruction. In Windows that is
// nothing: the processor runs the instruction, or WIN87EM.DLL takes its place. For DOS the library's emulator.asm has other numbers, and it comes before these.
struct Number16 {
    std::string_view name;
    std::uint16_t value;
};
constexpr Number16 kNumbers16[] = {{"__AHSHIFT", 12}, {"__AHINCR", 0x1000}, {"FIARQQ", 0}, {"FICRQQ", 0}, {"FIDRQQ", 0}, {"FIERQQ", 0},
                                                                     {"FISRQQ", 0}, {"FIWRQQ", 0}, {"FJARQQ", 0}, {"FJCRQQ", 0}, {"FJSRQQ", 0}};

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

// A small object of OMF, put together by hand.
class SmallObject16 {
public:
    SmallObject16() { record(kHeader, counted("clib")); }
    void number(std::string_view name, std::uint16_t value) {
        Bytes body = {0, 0, 0, 0};                       // (of no group and no segment, in the frame 0)
        put(body, name);
        body.insert(body.end(), {static_cast<std::uint8_t>(value), static_cast<std::uint8_t>(value >> 8), 0});
        record(kPublic, body);
    }
    // The first name is another for the second.
    void alias(std::string_view name, std::string_view other) {
        Bytes body = counted(name);
        put(body, other);
        record(kAlias, body);
    }
    // The name is a function of a DLL, by its number there.
    void import(std::string_view name, std::string_view module, std::uint16_t number) {
        Bytes body = {0, 0xA0, 1, 1};                    // (a comment that the linker reads: an import, by number)
        put(body, name);
        put(body, module);
        body.insert(body.end(), {static_cast<std::uint8_t>(number), static_cast<std::uint8_t>(number >> 8)});
        record(kComment, body);
    }
    Bytes bytes() {
        record(kEnd, {0});
        return std::move(out_);
    }

private:
    static constexpr std::uint8_t kHeader = 0x80, kPublic = 0x90, kEnd = 0x8A, kComment = 0x88, kAlias = 0xC6;
    static void put(Bytes& to, std::string_view name) {
        to.push_back(static_cast<std::uint8_t>(name.size()));
        to.insert(to.end(), name.begin(), name.end());
    }
    static Bytes counted(std::string_view name) {
        Bytes out;
        put(out, name);
        return out;
    }
    void record(std::uint8_t kind, const Bytes& body) {
        const std::size_t size = body.size() + 1, start = out_.size();
        out_.insert(out_.end(), {kind, static_cast<std::uint8_t>(size), static_cast<std::uint8_t>(size >> 8)});
        out_.insert(out_.end(), body.begin(), body.end());
        std::uint8_t sum = 0;
        for (std::size_t i = start; i < out_.size(); ++i) sum = static_cast<std::uint8_t>(sum + out_[i]);
        out_.push_back(static_cast<std::uint8_t>(0x100 - sum));
    }

    Bytes out_;
};

Bytes number16(std::string_view name, std::uint16_t value) {
    SmallObject16 o;
    o.number(name, value);
    return o.bytes();
}

Bytes second_name16(std::string_view name, std::string_view other) {
    SmallObject16 o;
    o.alias(name, other);
    return o.bytes();
}

// What Windows has in the place of a coprocessor.
constexpr std::string_view kFloatingOfWindows = "__fpMath";

Bytes floating_of_windows() {
    SmallObject16 o;
    o.import(kFloatingOfWindows, "WIN87EM", 1);
    return o.bytes();
}

bool is_coff(ByteView object) { return object.size() > 2 && object[0] == 0x4c && object[1] == 0x01; }

// The functions that stand each for itself in an object of 16 bits (/Gy): the linker takes those that are called.
std::set<std::string> functions_apart(ByteView object) {
    constexpr std::uint8_t kLnames = 0x96, kLocalLnames = 0xCA, kComdat = 0xC2, kLargeComdat = 0xC3, kIsLocal = 4;
    std::vector<std::string> names = {""};
    std::set<std::string> out;
    for (const auto& record : formats::omf::walk(object).records) {
        std::size_t at = 0;
        const auto byte = [&] { return at < record.payload.size() ? record.payload[at++] : std::uint8_t{0}; };
        const auto index = [&] {
            const std::uint8_t first = byte();
            return (first & 0x80) != 0 ? std::size_t{first & 0x7Fu} << 8 | byte() : std::size_t{first};
        };
        if (record.type == kLnames || record.type == kLocalLnames) {
            while (at < record.payload.size()) {
                std::string name(byte(), '\0');
                for (char& c : name) c = static_cast<char>(byte());
                names.push_back(std::move(name));
            }
        } else if (record.type == kComdat || record.type == kLargeComdat) {
            const std::uint8_t flags = byte(), selection = byte();
            at += record.type == kComdat ? 3 : 5;               // (the alignment and where the bytes go)
            index();                                            // (the type)
            if ((selection & 0x0F) == 0) {                      // (it has a segment: the group, the segment, or a frame)
                const std::size_t group = index(), segment = index();
                if (group == 0 && segment == 0) at += 2;
            }
            if (const std::size_t name = index(); (flags & kIsLocal) == 0 && name < names.size()) out.insert(names[name]);
        }
    }
    return out;
}

std::pair<std::set<std::string>, std::set<std::string>> names_of(ByteView object) {
    if (!is_coff(object)) {
        auto names = formats::omf::names_of(object);
        names.first.merge(functions_apart(object));
        names.second.erase("?");                              // (a static function that stands for itself: its name is in the list of the local ones)
        for (const auto& [name, communal] : formats::omf::read(object).communals) names.first.insert(name);     // (a variable without a value is there, too)
        return names;
    }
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
    // (each is read when it is asked for first)
    if (system == System::Dos) {
        static const std::vector<Source> dos = read_sources({"dos", "int21"});
        return dos;
    }
    if (system == System::Windows16) {
        static const std::vector<Source> windows16 = read_sources({"win16", "int21"});
        return windows16;
    }
    if (system == System::Windows16Library) {
        // What a DLL has of its own takes the place of a program's.
        static const std::vector<Source> library = [] {
            const auto is_own = [](const Source& s) { return s.name.starts_with("system/win16_library/"); };
            std::vector<Source> all = read_sources({"win16_library", "win16", "int21"});
            std::set<std::string> own;
            for (const Source& s : all)
                if (is_own(s)) own.insert(s.gives.begin(), s.gives.end());
            std::erase_if(all, [&](const Source& s) { return !is_own(s) && std::ranges::any_of(s.gives, [&](const std::string& name) { return own.contains(name); }); });
            return all;
        }();
        return library;
    }
    static const std::vector<Source> win32 = read_sources({"win32"});
    return win32;
}

std::set<std::string> given(std::span<const Bytes> objects) {
    std::set<std::string> held;
    for (const Bytes& object : objects) held.merge(names_of(object).first);
    return held;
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
void compile(std::vector<std::string> files, const stdfs::path& to, const Target& target) {
    const bool is_16 = target.system != System::Win32;
    const auto run = [&](own_tools::Tool tool, const std::vector<std::string>& words) {
        const ToolOutcome done = own_tools::run(tool, is_16 ? Processor::i86 : Processor::i386, words, to, {{"INCLUDE", fs::to_text(include_folder())}});
        if (done.exit_code != 0) throw Error(std::format("CodeBreaker's C library does not compile:\n{}{}", done.out, done.err));
    };
    const auto assembled = std::ranges::stable_partition(files, [](const std::string& name) { return !name.ends_with(".asm"); });
    if (!assembled.empty()) {
        std::vector<std::string> words = {"/nologo", "/c", "/Cp"};
        if (is_16) words.emplace_back("/FPi");           // (floating instructions are marked, for a machine without a coprocessor)
        if (is_16 && target.has_far_code()) words.emplace_back("/DFAR_CODE");
        if (is_16 && target.has_far_data()) words.emplace_back("/DFAR_DATA");
        words.insert(words.end(), assembled.begin(), assembled.end());
        run(own_tools::Tool::Assembler, words);
        files.erase(assembled.begin(), assembled.end());
    }
    if (files.empty()) return;
    // Where calls are far, each source would have a code segment of its own, and a file for Windows gives each segment some hundred bytes more. So the library's code is
    // in two: the math, and all else. Either stays below 64 KB when a program needs everything.
    const auto is_math = [](const std::string& name) {
        const stdfs::path path(name), place = path.parent_path().filename();
        return place == "math" || place == "numbers" || place == "long_double" || path.stem() == "processor";
    };
    const bool has_segments = is_16 && target.has_far_code();
    // The folder far_data: the usual functions once more, for far pointers. They are far functions in every memory model, so the large one makes them.
    const auto is_far = [](const std::string& name) { return stdfs::path(name).parent_path().filename() == "far_data"; };
    const auto translate = [&](const std::vector<std::string>& some, const char* segment, char model) {
        if (some.empty()) return;
        std::vector<std::string> words = {"/nologo", "/c", "/O1", "/W0", "/Zl"};
        if (has_segments || model != target.model) words.push_back(std::string("/NT") + segment);
        if (is_16) words.insert(words.end(), {std::string("/A") + model + (target.system == System::Windows16Library ? "w" : ""), "/Gs", "/Gy"});
        if (target.system == System::Windows16Library) words.emplace_back("/D_LIB_DLL");
        words.insert(words.end(), some.begin(), some.end());
        run(own_tools::Tool::Compiler, words);
    };
    const auto every_second = [&](std::size_t first) {
        std::vector<std::string> math, far_ones, others;
        for (std::size_t i = first; i < files.size(); i += 2) (is_far(files[i]) ? far_ones : has_segments && is_math(files[i]) ? math : others).push_back(files[i]);
        translate(math, "MATH_TEXT", target.model);
        translate(far_ones, "_TEXT", 'L');
        translate(others, "_TEXT", target.model);
    };
    // (it is waited for when this half throws, too: the folder must not go before)
    std::future<void> other;
    if (files.size() > 1) other = std::async(std::launch::async, every_second, 1);
    every_second(0);
    if (other.valid()) other.get();
}

}  // namespace

std::vector<Object> needed(std::span<const Bytes> program, const std::set<std::string>& also, Target target) {
    const std::vector<Source>& all = sources(target.system);
    const bool is_16 = target.system != System::Win32;
    std::map<std::string, std::size_t, std::less<>> source_of;
    for (std::size_t i = 0; i < all.size(); ++i)
        for (const std::string& name : all[i].gives) source_of.emplace(name.starts_with('@') ? name.substr(1) : "_" + name, i);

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
            if (wanted.contains(std::string(name)) && !named.contains(std::string(name))) wanted.insert(add(std::string(name), other, is_16 ? second_name16(name, other) : second_name(name, other)));
        if (is_16) {
            for (const auto& [name, value] : kNumbers16)
                if (wanted.contains(std::string(name)) && !source_of.contains(name) && !named.contains(std::string(name)) && !(is_windows16(target.system) && name.starts_with("__AH")))    // (KERNEL has these)
                    add(std::string(name), {}, number16(name, value));
            if (const std::string name(kFloatingOfWindows); is_windows16(target.system) && wanted.contains(name) && !named.contains(name)) add(name, {}, floating_of_windows());
            if (std::set<std::string> routines = long_routines_among(wanted); std::erase_if(routines, [&](const std::string& name) { return named.contains(name) || source_of.contains(name); }), !routines.empty()) {
                const bool far_code = target.has_far_code();
                named.insert(routines.begin(), routines.end());
                add(*routines.begin(), {}, long_routines_object(routines, far_code, "_TEXT", "CODE"));
            }
        } else {
            for (const auto& [name, value] : kNumbers)
                if (wanted.contains(std::string(name)) && !named.contains(std::string(name))) add(std::string(name), {}, number(name, value));
        }
        for (const std::string& name : wanted)
            if (const auto found = source_of.find(name); found != source_of.end() && taken.insert(found->second).second) round.push_back(found->second);
        if (round.empty()) break;
        std::vector<std::string> files;
        for (const std::size_t i : round) files.push_back(fs::to_text((root / all[i].name).make_preferred()));
        compile(files, place.path(), target);
        for (const std::size_t i : round) {
            made.push_back(fs::read_file(place.path() / stdfs::path(all[i].name).filename().replace_extension(".obj")));
            out.push_back({all[i].name, made.back()});
        }
    }
    return out;
}

}  // namespace cb::build::c_library
