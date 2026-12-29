// own_resources.cpp -- see build/own_resources.hpp.
#include "build/own_resources.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <map>
#include <utility>
#include <variant>
#include <vector>

#include "core/error.hpp"
#include "core/text.hpp"

namespace cb::build::own_resources {

namespace {

// The numbers of the kinds.
constexpr std::uint16_t kCursor = 1, kBitmap = 2, kIcon = 3, kMenu = 4, kDialog = 5, kString = 6, kFontDirectory = 7, kFont = 8, kAccelerator = 9, kGroupCursor = 12,
                        kGroupIcon = 14;
constexpr std::uint16_t kMoveable = 0x10, kPure = 0x20, kPreload = 0x40, kDiscardable = 0x1000;
constexpr std::uint32_t kStyleHasFont = 0x40, kStyleChild = 0x40000000, kStyleVisible = 0x10000000;
constexpr std::uint16_t kLastItem = 0x80, kPopup = 0x10;
constexpr std::size_t kStringsInBlock = 16, kBitmapFileHeader = 14, kFontHeader = 0x71;

struct NamedValue {
    std::string_view name;
    std::uint32_t value;
};
constexpr std::array<NamedValue, 6> kMenuWords = {
    {{"GRAYED", 0x01}, {"INACTIVE", 0x02}, {"CHECKED", 0x08}, {"MENUBARBREAK", 0x20}, {"MENUBREAK", 0x40}, {"HELP", 0x4000}}};
constexpr std::array<NamedValue, 4> kKeyWords = {{{"NOINVERT", 0x02}, {"SHIFT", 0x04}, {"CONTROL", 0x08}, {"ALT", 0x10}}};
constexpr std::array<NamedValue, 6> kControlClasses = {{{"BUTTON", 0x80}, {"EDIT", 0x81}, {"STATIC", 0x82}, {"LISTBOX", 0x83}, {"SCROLLBAR", 0x84}, {"COMBOBOX", 0x85}}};

template <std::size_t N>
std::optional<std::uint32_t> value_of(const std::array<NamedValue, N>& names, std::string_view word) {
    const auto at = std::find_if(names.begin(), names.end(), [&](const NamedValue& n) { return text::iequals(n.name, word); });
    return at == names.end() ? std::nullopt : std::optional<std::uint32_t>(at->value);
}

// A mistake in the script, at a line.
struct Mistake {
    std::size_t line;
    std::string what;
};

struct Token {
    enum class Kind { Word, Number, Text, Mark, End } kind = Kind::End;
    std::string text;            // (a text without its quotes, its escapes read)
    std::uint32_t number = 0;
    std::size_t line = 0;
};

class Reader {
public:
    explicit Reader(std::string_view script) : script_(script) { take(); }

    const Token& now() const { return now_; }
    Token take();
    bool at_word(std::string_view word) const { return now_.kind == Token::Kind::Word && text::iequals(now_.text, word); }
    bool skip_word(std::string_view word) { return at_word(word) && (take(), true); }
    bool skip_mark(char mark) { return now_.kind == Token::Kind::Mark && now_.text.front() == mark && (take(), true); }
    [[noreturn]] void fail(const std::string& what) const { throw Mistake{now_.line, what}; }
    void word(std::string_view name) {
        if (!skip_word(name)) fail(std::format("{} is expected", name));
    }
    void comma() {
        if (!skip_mark(',')) fail("a comma is expected");
    }
    std::string text() {
        if (now_.kind != Token::Kind::Text) fail("a text in quotes is expected");
        return take().text;
    }
    // Numbers joined by | (NOT n takes the bits of n away), added to or taken from `from`.
    std::uint32_t number(std::uint32_t from = 0);
    std::uint16_t word_number() {
        const std::uint32_t n = number();
        if (n > 0xFFFF && n < 0xFFFF8000u) fail("a number of 16 bits is expected");
        return static_cast<std::uint16_t>(n);
    }

private:
    Token next();
    char look(std::size_t ahead = 0) const { return at_ + ahead < script_.size() ? script_[at_ + ahead] : '\0'; }

    std::string_view script_;
    std::size_t at_ = 0, line_ = 1;
    Token now_;
};

Token Reader::take() {
    Token was = std::exchange(now_, Token{});
    now_ = next();
    return was;
}

Token Reader::next() {
    for (;;) {
        const char c = look();
        if (c == '\n') ++line_;
        if (c != '\0' && text::is_space(c)) {
            ++at_;
        } else if (c == '/' && look(1) == '*') {
            const std::size_t end = script_.find("*/", at_ + 2);
            if (end == std::string_view::npos) throw Mistake{line_, "the comment does not end"};
            line_ += static_cast<std::size_t>(std::count(script_.begin() + static_cast<std::ptrdiff_t>(at_), script_.begin() + static_cast<std::ptrdiff_t>(end), '\n'));
            at_ = end + 2;
        } else if (c == '/' && look(1) == '/') {
            at_ = std::min(script_.find('\n', at_), script_.size());
        } else {
            break;
        }
    }
    Token t;
    t.line = line_;
    if (at_ >= script_.size()) return t;
    const char c = look();
    const auto is_word = [](char x) { return (x >= 'a' && x <= 'z') || (x >= 'A' && x <= 'Z') || (x >= '0' && x <= '9') || x == '_'; };
    if (c == '"') {
        t.kind = Token::Kind::Text;
        for (++at_;; ++at_) {
            const char x = look();
            if (at_ >= script_.size() || x == '\n') throw Mistake{line_, "the text does not end"};
            if (x == '"') {
                if (look(1) != '"') break;
                ++at_;
                t.text.push_back('"');
            } else if (x != '\\') {
                t.text.push_back(x);
            } else {
                const char e = look(1);
                ++at_;
                if (e >= '0' && e <= '7') {
                    unsigned value = 0;
                    std::size_t digits = 0;
                    for (; digits < 3 && look(digits) >= '0' && look(digits) <= '7'; ++digits) value = value * 8 + static_cast<unsigned>(look(digits) - '0');
                    at_ += digits - 1;
                    t.text.push_back(static_cast<char>(value));
                } else if (e == 'n') {
                    t.text.push_back('\n');
                } else if (e == 't') {
                    t.text.push_back('\t');
                } else if (e == 'r') {
                    t.text.push_back('\r');
                } else if (e == '\\' || e == '"') {
                    t.text.push_back(e);
                } else {
                    throw Mistake{line_, std::format("\\{} in a text", e)};
                }
            }
        }
        ++at_;
        return t;
    }
    if (is_word(c)) {
        const std::size_t from = at_;
        while (is_word(look())) ++at_;
        t.text = std::string(script_.substr(from, at_ - from));
        t.kind = Token::Kind::Word;
        if (c >= '0' && c <= '9') {
            std::string_view digits = t.text;
            if (digits.ends_with('L') || digits.ends_with('l')) digits.remove_suffix(1);
            const bool hex = digits.size() > 2 && (digits.starts_with("0x") || digits.starts_with("0X"));
            const auto value = text::parse_int<std::uint32_t>(hex ? digits.substr(2) : digits, hex ? 16 : 10);
            if (!value) throw Mistake{line_, std::format("{} is no number", t.text)};
            t.kind = Token::Kind::Number;
            t.number = *value;
        }
        return t;
    }
    t.kind = Token::Kind::Mark;
    t.text.assign(1, c);
    ++at_;
    return t;
}

std::uint32_t Reader::number(std::uint32_t from) {
    do {
        const bool away = skip_word("NOT");
        const bool negative = skip_mark('-');
        if (now_.kind != Token::Kind::Number) fail("a number is expected");
        std::uint32_t n = take().number;
        if (negative) n = 0u - n;
        from = away ? from & ~n : from | n;
    } while (skip_mark('|'));
    return from;
}

using Name = std::variant<std::uint16_t, std::string>;   // a number, or a text

class Compiler {
public:
    Compiler(std::string_view script, const std::function<std::optional<Bytes>(const std::string&)>& read) : in_(script), read_(read) {}

    Bytes run() {
        while (in_.now().kind != Token::Kind::End) statement();
        put_strings();
        put_font_directory();
        return std::move(out_);
    }

private:
    struct Block {
        std::uint16_t flags = 0;
        std::array<std::string, kStringsInBlock> strings;
    };

    static void u8(Bytes& to, std::uint32_t v) { to.push_back(static_cast<std::uint8_t>(v)); }
    static void u16(Bytes& to, std::uint32_t v) {
        u8(to, v);
        u8(to, v >> 8);
    }
    static void u32(Bytes& to, std::uint32_t v) {
        u16(to, v);
        u16(to, v >> 16);
    }
    static void text_with_end(Bytes& to, std::string_view s) {
        to.insert(to.end(), s.begin(), s.end());
        to.push_back(0);
    }
    // A number behind FFh, or a text.
    static void name(Bytes& to, const Name& n) {
        if (const auto* id = std::get_if<std::uint16_t>(&n)) {
            u8(to, 0xFF);
            u16(to, *id);
        } else {
            text_with_end(to, std::get<std::string>(n));
        }
    }

    Name name_or_number() {
        if (in_.now().kind == Token::Kind::Text) return in_.take().text;
        return in_.word_number();
    }
    std::uint16_t memory(std::uint16_t flags);
    Bytes file();
    void entry(const Name& kind, const Name& of, std::uint16_t flags, ByteView data);
    void statement();
    void images(const Name& of, bool icon);
    void font(const Name& of);
    Bytes dialog();
    void control(Bytes& to);
    void menu(Bytes& to);
    Bytes accelerators();
    void strings();
    void put_strings();
    void put_font_directory();

    Reader in_;
    const std::function<std::optional<Bytes>(const std::string&)>& read_;
    Bytes out_;
    std::uint16_t images_ = 0;                 // of icons and cursors, numbered together
    std::vector<std::pair<std::uint16_t, Bytes>> fonts_;
    std::vector<std::uint16_t> block_order_;   // the string blocks as the script came to them
    std::map<std::uint16_t, Block> blocks_;
};

// The memory words, over what the kind has when nothing is said. Where one of MOVEABLE, FIXED and DISCARDABLE is said, the others are said not to be.
std::uint16_t Compiler::memory(std::uint16_t flags) {
    bool placed = false, moveable = false, discardable = false;
    for (;;) {
        if (in_.skip_word("PRELOAD")) flags |= kPreload;
        else if (in_.skip_word("LOADONCALL")) flags &= static_cast<std::uint16_t>(~kPreload);
        else if (in_.skip_word("MOVEABLE")) placed = moveable = true;
        else if (in_.skip_word("FIXED")) placed = true, moveable = false;
        else if (in_.skip_word("DISCARDABLE")) placed = discardable = true;
        else if (in_.skip_word("PURE")) flags |= kPure;
        else if (in_.skip_word("IMPURE")) flags &= static_cast<std::uint16_t>(~(kPure | kDiscardable));
        else break;
    }
    if (!placed) return flags;
    flags &= static_cast<std::uint16_t>(~(kMoveable | kDiscardable));
    return static_cast<std::uint16_t>(flags | (moveable ? kMoveable : 0) | (discardable ? kDiscardable : 0));
}

Bytes Compiler::file() {
    const std::size_t line = in_.now().line;
    const std::string name = in_.text();
    std::optional<Bytes> data = read_(name);
    if (!data) throw Mistake{line, std::format("the file {} is not there", name)};
    return std::move(*data);
}

void Compiler::entry(const Name& kind, const Name& of, std::uint16_t flags, ByteView data) {
    name(out_, kind);
    name(out_, of);
    u16(out_, flags);
    u32(out_, static_cast<std::uint32_t>(data.size()));
    out_.insert(out_.end(), data.begin(), data.end());
}

void Compiler::statement() {
    if (in_.at_word("STRINGTABLE")) return strings();
    const Name of = name_or_number();
   
    if (in_.now().kind != Token::Kind::Word) {   // a kind of the module's own
        const Name kind = name_or_number();

        const std::uint16_t flags = memory(kMoveable | kPure | kDiscardable);
        return entry(kind, of, flags, file());
    }
    if (in_.skip_word("ICON")) return images(of, true);
    if (in_.skip_word("CURSOR")) return images(of, false);
    if (in_.skip_word("FONT")) return font(of);
    if (in_.skip_word("BITMAP")) {
        const std::uint16_t flags = memory(kMoveable | kPure | kDiscardable);
        const std::size_t line = in_.now().line;
        const Bytes data = file();
        if (data.size() < kBitmapFileHeader || data[0] != 'B' || data[1] != 'M') throw Mistake{line, "this is no bitmap file"};
        return entry(kBitmap, of, flags, ByteView(data).subspan(kBitmapFileHeader));
    }
    constexpr std::uint16_t kUsual = kMoveable | kPure | kDiscardable;
    if (in_.skip_word("DIALOG")) {
        const std::uint16_t flags = memory(kUsual);
        return entry(kDialog, of, flags, dialog());
    }
    if (in_.skip_word("MENU")) {
        const std::uint16_t flags = memory(kUsual);
        Bytes data(4);   // (its version and the size of its header: none)
        menu(data);
        return entry(kMenu, of, flags, data);
    }
    if (in_.skip_word("ACCELERATORS")) {
        const std::uint16_t flags = memory(kUsual);
        return entry(kAccelerator, of, flags, accelerators());
    }
    in_.fail(std::format("the statement {} is not known", in_.now().text));
}

// An icon or a cursor: a resource for each image of the file, numbered through the script, and the group that names them.
void Compiler::images(const Name& of, bool icon) {
    const std::uint16_t flags = memory(kMoveable | kPure | kDiscardable);
    const std::size_t line = in_.now().line;
    const Bytes data = file();
    const auto at16 = [&](std::size_t at) { return static_cast<std::uint16_t>(data.at(at) | data.at(at + 1) << 8); };
    const auto at32 = [&](std::size_t at) { return at16(at) | static_cast<std::uint32_t>(at16(at + 2)) << 16; };
    constexpr std::size_t kHeader = 6, kPlace = 16;
    if (data.size() < kHeader || at16(0) != 0 || at16(2) != (icon ? 1 : 2)) throw Mistake{line, icon ? "this is no icon file" : "this is no cursor file"};
    const std::size_t count = at16(4);
    if (data.size() < kHeader + count * kPlace) throw Mistake{line, "the file ends too early"};
    Bytes group(data.begin(), data.begin() + kHeader);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t place = kHeader + i * kPlace, size = at32(place + 8), from = at32(place + 12);
        if (from > data.size() || size > data.size() - from || size < 16) throw Mistake{line, "the file ends too early"};
        const std::uint16_t planes = at16(from + 12), bits = at16(from + 14);
        const std::uint16_t id = ++images_;
        Bytes image;
        if (icon) {
            group.insert(group.end(), data.begin() + static_cast<std::ptrdiff_t>(place), data.begin() + static_cast<std::ptrdiff_t>(place + 4));
        } else {   // (the image begins with the place that points; the group has the width and the height of the picture with its mask)
            u16(image, at16(place + 4));
            u16(image, at16(place + 6));
            u16(group, at16(from + 4));
            u16(group, at16(from + 8));
        }
        image.insert(image.end(), data.begin() + static_cast<std::ptrdiff_t>(from), data.begin() + static_cast<std::ptrdiff_t>(from + size));
        u16(group, planes);
        u16(group, bits);
        u32(group, static_cast<std::uint32_t>(image.size()));
        u16(group, id);
        entry(icon ? kIcon : kCursor, id, flags, image);
    }
    entry(icon ? kGroupIcon : kGroupCursor, of, flags, group);
}

void Compiler::font(const Name& of) {
    const std::uint16_t flags = memory(kMoveable | kPure | kDiscardable);
    const auto* id = std::get_if<std::uint16_t>(&of);
    if (id == nullptr) in_.fail("a font has a number, not a name");
    const std::size_t line = in_.now().line;
    Bytes data = file();
    if (data.size() < kFontHeader) throw Mistake{line, "this is no font file"};
    entry(kFont, of, flags, data);
    fonts_.emplace_back(*id, std::move(data));
}

// What Windows reads first of a file of fonts: each font's number, header, device and face.
void Compiler::put_font_directory() {
    if (fonts_.empty()) return;
    constexpr std::size_t kDevice = 0x65, kFace = 0x69;   // (where the header says where the texts are)
    Bytes out;
    u16(out, static_cast<std::uint32_t>(fonts_.size()));
    for (const auto& [id, font] : fonts_) {
        u16(out, id);
        out.insert(out.end(), font.begin(), font.begin() + kFontHeader);
        for (const std::size_t place : {kDevice, kFace}) {
            std::size_t at = font[place] | static_cast<std::size_t>(font[place + 1]) << 8 | static_cast<std::size_t>(font[place + 2]) << 16 | static_cast<std::size_t>(font[place + 3]) << 24;
            if (at != 0)
                while (at < font.size() && font[at] != 0) out.push_back(font[at++]);
            out.push_back(0);
        }
    }
    entry(kFontDirectory, std::string("FONTDIR"), kPreload | kMoveable, out);
}

Bytes Compiler::dialog() {
    std::array<std::uint16_t, 4> place{};
    for (std::size_t i = 0; i < place.size(); ++i) {
        if (i != 0) in_.comma();
        place[i] = in_.word_number();
    }
    std::uint32_t style = kStyleVisible | 0x80880000;   // (a popup with a frame, when nothing is said)
    Name menu_name = std::string(), window_class = std::string();
    std::string caption, face;
    std::uint16_t points = 0;
    bool has_font = false;
    while (!in_.at_word("BEGIN")) {
        if (in_.skip_word("STYLE")) {
            style = in_.number();
        } else if (in_.skip_word("CAPTION")) {
            caption = in_.text();
        } else if (in_.skip_word("MENU")) {
            menu_name = name_or_number();
        } else if (in_.skip_word("CLASS")) {
            window_class = name_or_number();
        } else if (in_.skip_word("FONT")) {
            has_font = true;
            points = in_.word_number();
            in_.comma();
            face = in_.text();
        } else {
            in_.fail(std::format("{} in a dialog", in_.now().text));
        }
    }
    in_.word("BEGIN");
    Bytes controls;
    std::size_t count = 0;
    for (; !in_.at_word("END"); ++count) control(controls);
    if (count > 0xFF) in_.fail("more than 255 controls");
    in_.word("END");
    Bytes out;
    u32(out, has_font ? style | kStyleHasFont : style);
    u8(out, static_cast<std::uint32_t>(count));
    for (const std::uint16_t v : place) u16(out, v);
    name(out, menu_name);
    name(out, window_class);
    text_with_end(out, caption);
    if (has_font) {
        u16(out, points);
        text_with_end(out, face);
    }
    out.insert(out.end(), controls.begin(), controls.end());
    return out;
}

// CONTROL text, id, class, style, x, y, width, height
void Compiler::control(Bytes& to) {
    in_.word("CONTROL");
    const Name said = name_or_number();
    in_.comma();
    const std::uint16_t id = in_.word_number();
    in_.comma();
    const std::string window_class = in_.text();
    in_.comma();
    const std::uint32_t style = in_.number(kStyleChild | kStyleVisible);
    for (int i = 0; i < 4; ++i) {
        in_.comma();
        u16(to, in_.word_number());
    }
    if (in_.now().kind == Token::Kind::Mark) in_.fail("an extended style is not for 16 bits");
    u16(to, id);
    u32(to, style);
    if (const auto standard = value_of(kControlClasses, window_class)) u8(to, *standard);
    else text_with_end(to, window_class);
    name(to, said);
    u8(to, 0);   // (nothing more for the window)
}

void Compiler::menu(Bytes& to) {
    in_.word("BEGIN");
    if (in_.at_word("END")) in_.fail("a menu without an item");
    while (!in_.skip_word("END")) {
        const std::size_t start = to.size();
        const bool popup = in_.skip_word("POPUP");
        if (!popup) in_.word("MENUITEM");
        std::uint32_t flags = popup ? kPopup : 0;
        std::uint16_t id = 0;
        std::string said;
        if (popup || !in_.skip_word("SEPARATOR")) {
            said = in_.text();
            if (!popup) {
                in_.comma();
                id = in_.word_number();
            }
            while (in_.skip_mark(',')) {
                const auto word = value_of(kMenuWords, in_.now().text);
                if (in_.now().kind != Token::Kind::Word || !word) in_.fail(std::format("{} for an item of a menu", in_.now().text));
                in_.take();
                flags |= *word;
            }
        }
        u16(to, flags);
        if (!popup) u16(to, id);
        text_with_end(to, said);
        if (popup) menu(to);
        if (in_.at_word("END")) to[start] |= kLastItem;
    }
}

Bytes Compiler::accelerators() {
    Bytes out;
    std::size_t last = 0;
    in_.word("BEGIN");
    while (!in_.skip_word("END")) {
        const std::uint16_t key = in_.word_number();
        in_.comma();
        const std::uint16_t id = in_.word_number();
        std::uint32_t flags = 0;
        while (in_.skip_mark(',')) {
            if (in_.skip_word("VIRTKEY")) {
                flags |= 1;
            } else if (!in_.skip_word("ASCII")) {
                const auto word = value_of(kKeyWords, in_.now().text);
                if (in_.now().kind != Token::Kind::Word || !word) in_.fail(std::format("{} for a key", in_.now().text));
                in_.take();
                flags |= *word;
            }
        }
        last = out.size();
        u8(out, flags);
        u16(out, key);
        u16(out, id);
    }
    if (out.empty()) in_.fail("no key");
    out[last] |= kLastItem;
    return out;
}

void Compiler::strings() {
    in_.word("STRINGTABLE");
    const std::uint16_t flags = memory(kMoveable | kPure | kDiscardable);
    in_.word("BEGIN");
    while (!in_.skip_word("END")) {
        const std::uint16_t id = in_.word_number();
        in_.skip_mark(',');
        const std::string said = in_.text();
        if (said.size() > 0xFF) in_.fail("a text of more than 255 characters");
        const std::uint16_t block = static_cast<std::uint16_t>(id / kStringsInBlock + 1);
        const auto [at, first] = blocks_.try_emplace(block);
        if (first) {
            block_order_.push_back(block);
            at->second.flags = flags;
        }
        std::string& place = at->second.strings[id % kStringsInBlock];
        if (!place.empty()) in_.fail(std::format("the text {} is there already", id));
        place = said;
    }
}

void Compiler::put_strings() {
    for (const std::uint16_t id : block_order_) {
        const Block& block = blocks_.at(id);
        Bytes data;
        for (const std::string& s : block.strings) {
            u8(data, static_cast<std::uint32_t>(s.size()));
            data.insert(data.end(), s.begin(), s.end());
        }
        entry(kString, id, block.flags, data);
    }
}

}  // namespace

Compiled compile(std::string_view script, const std::function<std::optional<Bytes>(const std::string& name)>& read) {
    try {
        return {Compiler(script, read).run(), {}};
    } catch (const Mistake& m) {
        return {std::nullopt, std::format("({}): Error! {}", m.line, m.what)};
    }
}

}  // namespace cb::build::own_resources
