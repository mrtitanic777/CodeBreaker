#include "build/rc/compiler.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <utility>

#include "build/rc/data.hpp"
#include "build/rc/images.hpp"
#include "build/rc/reader.hpp"
#include "build/rc/resource_file.hpp"
#include "build/rc/statements.hpp"
#include "core/text.hpp"

namespace cb::build::rc {

bool read_heading(Reader& in, Heading& heading) {
    if (in.skip_word("LANGUAGE")) {
        const std::uint32_t primary = in.expression(Say::LanguageNumber).value;
        in.skip_comma();
        heading.language = static_cast<std::uint16_t>(primary | in.expression(Say::LanguageNumber).value << 10);
    } else if (in.skip_word("VERSION")) {
        heading.version = in.expression(Say::LanguageNumber).value;
    } else if (in.skip_word("CHARACTERISTICS")) {
        heading.characteristics = in.expression(Say::LanguageNumber).value;
    } else {
        return false;
    }
    return true;
}

namespace {

constexpr std::uint16_t kUsual = memory::kMoveable | memory::kPure, kGoesAway = kUsual | memory::kDiscardable;
constexpr std::size_t kStringsInBlock = 16;

struct KindWord {
    std::string_view word;
    Kind kind;
    bool is_only_32;
};
constexpr std::array<KindWord, 14> kKinds{{{"CURSOR", Kind::GroupCursor, false},
                                           {"ICON", Kind::GroupIcon, false},
                                           {"BITMAP", Kind::Bitmap, false},
                                           {"MENU", Kind::Menu, false},
                                           {"DIALOG", Kind::Dialog, false},
                                           {"STRINGTABLE", Kind::String, false},
                                           {"FONTDIR", Kind::FontDirectory, false},
                                           {"FONT", Kind::Font, false},
                                           {"ACCELERATORS", Kind::Accelerators, false},
                                           {"RCDATA", Kind::RcData, false},
                                           {"VERSIONINFO", Kind::Version, false},
                                           {"MESSAGETABLE", Kind::MessageTable, true},
                                           {"DLGINCLUDE", Kind::DialogInclude, true},
                                           {"PLUGPLAY", Kind::PlugPlay, true}}};

class Compiler {
public:
    Compiler(const std::string& script, const std::string& file, const Options& options, const ReadFile& read)
        : options_(options), in_(script, file, options), read_(read), out_(options) {
        standard_.language = options.language;
    }

    Compiled run() {
        Compiled made;
        try {
            while (!in_.at_end()) statement();
            if (options_.is_of_module) put_strings();
            put_font_directory();
            if (!options_.is_of_module) put_strings();
            made.res = out_.take();
        } catch (const Fault& f) {
            say_warnings(made);
            made.said.push_back(text_of(f, options_.is_32));
            return made;
        }
        say_warnings(made);
        return made;
    }

private:
    struct Block {
        Heading heading;
        std::array<std::optional<Text>, kStringsInBlock> strings;
    };

    void say_warnings(Compiled& made) const {
        for (const Fault& f : in_.warnings()) made.said.push_back(text_of(f, options_.is_32));
    }
    std::uint16_t memory(std::uint16_t flags);
    std::uint16_t memory_of_module(std::uint16_t flags);
    Bytes file(std::string& name);
    Bytes file() {
        std::string name;
        return file(name);
    }
    void statement();
    void resource(Heading heading);
    void images(Heading heading, bool is_icon);
    void bitmap(Heading heading);
    void font(Heading heading);
    void dialog_include(Heading heading);
    void own(Heading heading, bool needs_block);
    void strings();
    void put_strings();
    void put_font_directory();

    Options options_;
    Reader in_;
    const ReadFile& read_;
    ResourceFile out_;
    Heading standard_;                              // LANGUAGE, VERSION and CHARACTERISTICS as statements of their own
    std::uint16_t images_ = 0;                      // of icons and cursors, numbered together
    bool preloads_ = false;                         // the last memory words had PRELOAD
    std::vector<std::pair<std::uint16_t, Bytes>> fonts_;
    bool has_font_directory_ = false;
    std::vector<std::pair<std::uint16_t, std::uint16_t>> block_order_;      // the string blocks as the script came to them: number, language
    std::map<std::pair<std::uint16_t, std::uint16_t>, Block> blocks_;
};

// The memory words one after the other, over what the kind has when nothing is said.
std::uint16_t Compiler::memory(std::uint16_t flags) {
    if (options_.is_of_module) return memory_of_module(kGoesAway);
    struct Word {
        std::string_view word;
        std::uint16_t with, without;
    };
    constexpr std::uint16_t kGone = memory::kDiscardable;
    constexpr std::array<Word, 9> kWords{{{"PRELOAD", memory::kPreload, 0},
                                          {"LOADONCALL", 0, memory::kPreload},
                                          {"MOVEABLE", memory::kMoveable, 0},
                                          {"FIXED", 0, memory::kMoveable | kGone},
                                          {"DISCARDABLE", kGoesAway, 0},
                                          {"PURE", memory::kPure, 0},
                                          {"SHARED", memory::kPure, 0},
                                          {"IMPURE", 0, memory::kPure | kGone},
                                          {"NONSHARED", 0, memory::kPure | kGone}}};
    preloads_ = false;
    for (;;) {
        const auto said = std::ranges::find_if(kWords, [&](const Word& w) { return in_.skip_raw_word(w.word); });
        if (said == kWords.end()) return flags;
        flags = static_cast<std::uint16_t>((flags & ~said->without) | said->with);
        if (said == kWords.begin()) preloads_ = true;
    }
}

// In a module's script one of MOVEABLE, FIXED and DISCARDABLE says that the others are not so.
std::uint16_t Compiler::memory_of_module(std::uint16_t flags) {
    bool is_placed = false;
    std::uint16_t place = 0;
    for (;;) {
        if (in_.skip_raw_word("PRELOAD")) flags |= memory::kPreload;
        else if (in_.skip_raw_word("LOADONCALL")) flags &= static_cast<std::uint16_t>(~memory::kPreload);
        else if (in_.skip_raw_word("MOVEABLE")) is_placed = true, place |= memory::kMoveable;
        else if (in_.skip_raw_word("FIXED")) is_placed = true, place &= static_cast<std::uint16_t>(~memory::kMoveable);
        else if (in_.skip_raw_word("DISCARDABLE")) is_placed = true, place |= memory::kDiscardable;
        else if (in_.skip_raw_word("PURE")) flags |= memory::kPure;
        else if (in_.skip_raw_word("IMPURE")) flags &= static_cast<std::uint16_t>(~(memory::kPure | memory::kDiscardable));
        else break;
    }
    if (!is_placed) return flags;
    return static_cast<std::uint16_t>((flags & ~(memory::kMoveable | memory::kDiscardable)) | place);
}

Bytes Compiler::file(std::string& name) {
    name = in_.file_name();
    std::optional<Bytes> data = read_(name);
    if (!data) in_.stop(Say::FileNotFound, name.empty() ? in_.last_raw_word() : name);
    return std::move(*data);
}

void Compiler::statement() {
    if (in_.skip_raw_word("STRINGTABLE")) return strings();
    if (options_.is_32)
        for (const std::string_view word : {"LANGUAGE", "VERSION", "CHARACTERISTICS"})
            if (text::iequals(in_.look_raw_word(), word)) return static_cast<void>(read_heading(in_, standard_));
    Heading heading = standard_;
    heading.name = in_.name();
    if (in_.at_end()) return;                       // (a word alone at the end says nothing)
    heading.kind = in_.name();
    if (const auto* word = std::get_if<std::string>(&heading.kind)) {
        const auto known = std::ranges::find_if(kKinds, [&](const KindWord& k) { return k.word == *word && (options_.is_32 || !k.is_only_32); });
        if (known != kKinds.end()) {
            heading.kind = static_cast<std::uint16_t>(known->kind);
        } else if (options_.is_32 && (*word == "DIALOGEX" || *word == "MENUEX")) {
            heading.memory = memory(kGoesAway);
            const bool is_dialog = *word == "DIALOGEX";
            heading.kind = static_cast<std::uint16_t>(is_dialog ? Kind::Dialog : Kind::Menu);
            const Bytes data = is_dialog ? dialog_ex(in_, heading) : menu_ex(in_, heading);
            return out_.add(heading, data);
        } else if (options_.is_32 && *word == "VXD") {
            heading.kind = static_cast<std::uint16_t>(Kind::Vxd);
        }
    } else if (options_.is_of_module) {             // (a number is a kind of its own there)
        return own(heading, false);
    }
    resource(heading);
}

void Compiler::resource(Heading heading) {
    const auto* number = std::get_if<std::uint16_t>(&heading.kind);
    if (number == nullptr) return own(heading, false);
    const auto add = [&](std::uint16_t usual, auto&& made) {
        heading.memory = memory(usual);
        const Bytes data = made();
        out_.add(heading, data);
    };
    switch (static_cast<Kind>(*number)) {
    case Kind::GroupIcon: return images(heading, true);
    case Kind::GroupCursor: return images(heading, false);
    case Kind::Bitmap: return bitmap(heading);
    case Kind::Font: return font(heading);
    case Kind::Menu: return add(kGoesAway, [&] { return menu(in_, heading); });
    case Kind::Dialog: return add(kGoesAway, [&] { return dialog(in_, heading); });
    case Kind::Accelerators: return add(kUsual, [&] { return accelerators(in_, heading); });
    case Kind::Version: return add(kUsual, [&] { return version_info(in_); });
    case Kind::DialogInclude:
        if (options_.is_32) return dialog_include(heading);
        break;
    case Kind::RcData: return own(heading, !options_.is_32);
    case Kind::FontDirectory: has_font_directory_ = true; break;
    default: break;
    }
    own(heading, false);
}

// A kind of the script's own, or RCDATA: values between BEGIN and END, or a file.
void Compiler::own(Heading heading, bool needs_block) {
    heading.memory = memory(kUsual);
    if (options_.is_of_module || !in_.at_data()) {
        if (needs_block) in_.stop(Say::BeginInData);
        const Bytes data = file();
        return out_.add(heading, data);
    }
    in_.skip_begin();
    Data data(options_);
    put_values(in_, data, Say::DataValue);
    if (!options_.is_32 && data.size() > 0xFFFF) in_.stop(Say::TooLarge);
    out_.add(heading, data.take());
}

void Compiler::dialog_include(Heading heading) {
    heading.memory = memory(kGoesAway);
    Data data(options_);
    data.bytes(as_bytes(in_.file_name()));
    data.u16(0);
    out_.add(heading, data.take());
}

void Compiler::bitmap(Heading heading) {
    heading.memory = memory(kUsual);
    std::string name;
    const Bytes data = file(name);
    std::optional<Say> fault;
    const Bytes made = rc::bitmap(data, fault);
    if (fault) in_.stop(*fault, name);
    out_.add(heading, made);
}

// An icon or a cursor: a resource for each image of the file, numbered through the script, and the group that names them. 32 bits take the file of
// the one for the other, whose bytes then stay what they are.
void Compiler::images(Heading heading, bool is_icon) {
    const std::uint16_t flags = memory(memory::kMoveable | memory::kDiscardable);
    std::string name;
    const Bytes data = file(name);
    const std::optional<Images> made = rc::images(data, static_cast<std::uint16_t>(images_ + 1));
    if (!made || (!options_.is_32 && made->is_icon != is_icon)) in_.stop(Say::ImageFormat, name);
    Heading one = heading;
    one.kind = static_cast<std::uint16_t>(is_icon ? Kind::Icon : Kind::Cursor);
    one.memory = flags;
    for (const Bytes& image : made->images) {
        one.name = ++images_;
        out_.add(one, image);
    }
    heading.kind = static_cast<std::uint16_t>(is_icon ? Kind::GroupIcon : Kind::GroupCursor);
    heading.memory = options_.is_of_module || preloads_ ? flags : kGoesAway;
    out_.add(heading, made->group);
}

void Compiler::font(Heading heading) {
    heading.memory = memory(kGoesAway);
    const auto* id = std::get_if<std::uint16_t>(&heading.name);
    if (id == nullptr) in_.stop(Say::FontName);
    std::string name;
    Bytes data = file(name);
    if (!options_.is_32 && data.size() < kFontHeader) in_.stop(Say::ReadError);
    if (options_.is_32 && std::ranges::any_of(fonts_, [&](const auto& f) { return f.first == *id; })) return in_.warn(Say::FontTwice, std::to_string(*id));
    out_.add(heading, data);
    fonts_.emplace_back(*id, std::move(data));
}

void Compiler::put_font_directory() {
    if (fonts_.empty() || has_font_directory_) return;
    Heading heading = standard_;
    heading.kind = static_cast<std::uint16_t>(Kind::FontDirectory);
    heading.name = std::string("FONTDIR");
    heading.memory = memory::kPreload | memory::kMoveable;
    out_.add(heading, font_directory(fonts_, options_.is_32));
}

void Compiler::strings() {
    Heading heading = standard_;
    heading.kind = static_cast<std::uint16_t>(Kind::String);
    heading.memory = memory(kGoesAway);
    while (!in_.skip_begin())
        if (!options_.is_32 || !read_heading(in_, heading)) in_.stop_here(Say::BeginInStrings);
    if (in_.at_block_end() && !options_.is_of_module) in_.stop_here(Say::StringNumber);
    while (!in_.skip_block_end()) {
        const std::uint16_t id = in_.word_number(Say::StringNumber);
        in_.skip_comma();
        Text said = in_.text(Say::StringText);
        const std::pair key(static_cast<std::uint16_t>(id / kStringsInBlock + 1), heading.language);
        const auto [at, is_first] = blocks_.try_emplace(key);
        if (is_first) {
            block_order_.push_back(key);
            at->second.heading = heading;
            at->second.heading.name = key.first;
        }
        std::optional<Text>& place = at->second.strings[id % kStringsInBlock];
        if (place) in_.stop(Say::StringTwice);
        place = std::move(said);
    }
}

void Compiler::put_strings() {
    for (const auto& key : block_order_) {
        const Block& block = blocks_.at(key);
        Data data(options_);
        for (const std::optional<Text>& s : block.strings) {
            if (options_.is_32) {
                std::u16string all = s ? s->characters(options_.code_page) : std::u16string();
                while (all.ends_with(u'\0')) all.pop_back();
                data.u16(static_cast<std::uint32_t>(all.size()));
                for (const char16_t c : all) data.u16(c);
            } else {
                std::string all = s ? s->narrow : std::string();
                if (!options_.is_of_module) all.resize(std::min(all.size(), all.find('\0')));
                data.u8(static_cast<std::uint32_t>(all.size()));
                data.bytes(as_bytes(all));
            }
        }
        out_.add(block.heading, data.take());
    }
}

}  // namespace

Compiled compile(const std::string& script, const std::string& file, const Options& options, const ReadFile& read) {
    return Compiler(script, file, options, read).run();
}

}  // namespace cb::build::rc
