// DIALOG and DIALOGEX.
#include <algorithm>
#include <array>
#include <optional>
#include <vector>

#include "build/rc/data.hpp"
#include "build/rc/statements.hpp"
#include "core/text.hpp"

namespace cb::build::rc {
namespace {

constexpr std::uint32_t kPopupWithFrame = 0x80880000, kVisible = 0x10000000, kChild = 0x40000000, kCaption = 0x00C00000, kHasFont = 0x40;

struct Class {
    std::string_view name;
    std::uint16_t number;
};
constexpr std::array<Class, 6> kClasses{{{"BUTTON", 0x80}, {"EDIT", 0x81}, {"STATIC", 0x82}, {"LISTBOX", 0x83}, {"SCROLLBAR", 0x84}, {"COMBOBOX", 0x85}}};

struct Control {
    std::string_view word;
    std::uint16_t window_class;
    std::uint32_t style;
    bool has_text;
    bool is_only_32;
};
constexpr std::array<Control, 19> kControls{{
    {"LTEXT", 0x82, 0x50020000, true, false},
    {"CTEXT", 0x82, 0x50020001, true, false},
    {"RTEXT", 0x82, 0x50020002, true, false},
    {"PUSHBUTTON", 0x80, 0x50010000, true, false},
    {"DEFPUSHBUTTON", 0x80, 0x50010001, true, false},
    {"CHECKBOX", 0x80, 0x50010002, true, false},
    {"RADIOBUTTON", 0x80, 0x50000004, true, false},
    {"GROUPBOX", 0x80, 0x50000007, true, false},
    {"ICON", 0x82, 0x50000003, true, false},
    {"EDITTEXT", 0x81, 0x50810000, false, false},
    {"LISTBOX", 0x83, 0x50800001, false, false},
    {"COMBOBOX", 0x85, 0x50000000, false, false},
    {"SCROLLBAR", 0x84, 0x50000000, false, false},
    {"AUTOCHECKBOX", 0x80, 0x50010003, true, true},
    {"STATE3", 0x80, 0x50010005, true, true},
    {"AUTO3STATE", 0x80, 0x50010006, true, true},
    {"AUTORADIOBUTTON", 0x80, 0x50000009, true, true},
    {"PUSHBOX", 0x80, 0x5001000A, true, true},
    {"USERBUTTON", 0x80, 0x50010008, true, true},
}};

class Dialog {
public:
    Dialog(Reader& in, Heading& heading, bool is_ex) : in_(in), heading_(heading), is_32_(in.options().is_32), is_ex_(is_ex), controls_(in.options()) {}

    Bytes run();

private:
    using Place = std::array<std::uint16_t, 4>;

    Place place();
    void head();
    void font();
    void control();
    struct ClassName {
        Name name;
        bool is_number = false;         // the script gives a number
    };
    ClassName window_class();
    void put_class(const ClassName& window_class, Data& out) const;
    void check_id(std::uint32_t id);

    Reader& in_;
    Heading& heading_;
    bool is_32_, is_ex_;
    std::uint32_t style_ = kPopupWithFrame, extended_ = 0, help_ = 0;
    Name menu_ = std::string(), class_ = std::string();
    Text caption_, face_;
    bool has_caption_ = false, has_font_ = false;
    std::uint16_t points_ = 0, weight_ = 0;
    std::uint8_t italic_ = 0, character_set_ = 0;
    std::vector<std::uint32_t> ids_;
    std::size_t count_ = 0;
    Data controls_;
};

Dialog::Place Dialog::place() {
    Place p{};
    for (std::uint16_t& v : p) {
        in_.skip_comma();
        v = in_.word_number(Say::DialogNumber);
    }
    return p;
}

void Dialog::font() {
    has_font_ = true;
    points_ = in_.word_number(Say::PointSize);
    in_.skip_comma();
    face_ = in_.text(Say::FaceName);
    if (!is_ex_ || !in_.skip_comma()) return;
    weight_ = in_.word_number(Say::PointSize);
    if (!in_.skip_comma()) return;
    italic_ = in_.word_number(Say::PointSize) != 0 ? 1 : 0;
    if (in_.options().is_of_module && in_.skip_comma()) character_set_ = static_cast<std::uint8_t>(in_.word_number(Say::PointSize));   // (newer than 2.0's RC)
}

void Dialog::head() {
    while (!in_.skip_begin()) {
        if (in_.skip_word("STYLE")) {
            in_.skip_comma();
            style_ = in_.style(0, Say::DialogNumber);
            if (!is_32_) has_caption_ = false;          // (a caption said before does not count)
        } else if (in_.skip_word("CAPTION")) {
            caption_ = in_.text(Say::DialogTitle);
            has_caption_ = !in_.options().is_of_module;
        } else if (in_.skip_word("MENU")) {
            menu_ = in_.name_as_written();
        } else if (in_.skip_word("CLASS")) {
            if (in_.at_text()) class_ = in_.text().narrow;
            else class_ = in_.word_number(Say::DialogClass);
        } else if (in_.skip_word("FONT")) {
            font();
        } else if (is_32_ && in_.skip_word("EXSTYLE")) {
            extended_ = in_.style(0, Say::DialogNumber);
        } else if (!is_32_ || !read_heading(in_, heading_)) {
            in_.stop_here(Say::BeginInDialog);
        }
    }
}

// A class as a word (BUTTON), a text or a number.
Dialog::ClassName Dialog::window_class() {
    if (in_.at_number()) return {in_.word_number(Say::ControlClass), true};
    std::string word;
    if (in_.at_text()) {
        word = in_.text().narrow;
    } else {
        word = in_.look_word();
        in_.skip_word(word);
    }
    const auto known = std::ranges::find_if(kClasses, [&](const Class& c) { return text::iequals(c.name, word); });
    if (known != kClasses.end()) return {known->number};
    if (word.empty()) in_.stop_here(Say::ControlClass);
    return {word};
}

void Dialog::put_class(const ClassName& window_class, Data& out) const {
    const auto* number = std::get_if<std::uint16_t>(&window_class.name);
    if (number == nullptr || (is_32_ && !window_class.is_number)) return out.name(window_class.name);
    if (is_32_) {                                       // (2.0's RC makes a name of one character of a number, even of 128)
        out.u16(static_cast<std::uint16_t>(static_cast<std::int8_t>(*number)));
        out.u16(0);
    } else if (*number >= 0x80 && *number <= 0x85) {
        out.u8(*number);
    } else {
        out.u8(*number);
        out.u8(0);
    }
}

void Dialog::check_id(std::uint32_t id) {
    if (!is_32_) return;
    if (id != 0xFFFF && id != 0xFFFFFFFF && std::ranges::find(ids_, id) != ids_.end()) in_.warn(Say::ControlTwice, std::to_string(id));
    ids_.push_back(id);
}

void Dialog::control() {
    Text said;
    Name number_said = std::string();
    bool is_text = true;
    const auto text_of_control = [&] {
        is_text = in_.at_text();
        if (is_text) said = in_.text();
        else number_said = in_.word_number(Say::ControlText);
        in_.skip_comma();
    };
    std::uint32_t id = 0, style = 0, extended = 0, help = 0;
    ClassName window_class;
    Place at{};
    const auto more = [&] { return in_.skip_comma() && in_.at_style(); };
    if (in_.skip_word("CONTROL")) {
        in_.skip_comma();
        text_of_control();
        id = in_.expression(Say::ControlId).value;
        in_.skip_comma();
        window_class = this->window_class();
        in_.skip_comma();
        style = in_.style(kChild | kVisible, Say::DialogNumber);
        at = place();
    } else {
        const std::string word = in_.look_word();
        const auto known = std::ranges::find_if(kControls, [&](const Control& c) { return c.word == word && (is_32_ || !c.is_only_32); });
        if (known == kControls.end()) in_.stop_here(Say::ControlType);
        in_.skip_word(word);
        in_.skip_comma();
        if (known->has_text) text_of_control();
        id = in_.expression(Say::ControlId).value;
        at = place();
        window_class = {known->window_class};
        style = known->style;
        if (more()) style = in_.style(style, Say::DialogNumber);
    }
    if (is_32_ && more()) extended = in_.style(0, Say::DialogNumber);
    if (is_ex_ && more()) help = in_.expression().value;
    Data extra(in_.options());
    if (is_32_ && in_.skip_begin()) put_values(in_, extra, Say::DataValue);
    check_id(id);

    if (is_32_) controls_.align();
    if (is_ex_) {
        controls_.u32(help);
        controls_.u32(extended);
        controls_.u32(style);
    } else if (is_32_) {
        controls_.u32(style);
        controls_.u32(extended);
    }
    for (const std::uint16_t v : at) controls_.u16(v);
    if (is_ex_) controls_.u32(id);
    else controls_.u16(id);
    if (!is_32_) controls_.u32(style);
    put_class(window_class, controls_);
    if (is_text) controls_.text(said);
    else controls_.name(number_said);
    if (!is_32_) return controls_.u8(0);
    controls_.u16(static_cast<std::uint32_t>(extra.size()));
    controls_.bytes(extra.take());
}

Bytes Dialog::run() {
    if (in_.options().is_of_module) style_ |= kVisible;
    const Place at = place();
    if (is_ex_ && in_.skip_comma()) help_ = in_.expression(Say::DialogNumber).value;
    head();
    for (; !in_.skip_block_end(); ++count_) control();
    if (has_caption_) style_ |= kCaption;
    if (has_font_) style_ |= kHasFont;

    Data out(in_.options());
    if (is_ex_) {
        out.u16(1);
        out.u16(0xFFFF);
        out.u32(help_);
        out.u32(extended_);
        out.u32(style_);
    } else {
        out.u32(style_);
        if (is_32_) out.u32(extended_);
    }
    if (is_32_) out.u16(static_cast<std::uint32_t>(count_));
    else out.u8(static_cast<std::uint32_t>(count_));
    for (const std::uint16_t v : at) out.u16(v);
    out.name(menu_);
    out.name(class_);
    out.text(caption_);
    if (has_font_) {
        out.u16(points_);
        if (is_ex_) {
            out.u16(weight_);
            out.u8(italic_);
            out.u8(character_set_);
        }
        out.text(face_);
    }
    if (is_32_ && count_ != 0) out.align();
    out.bytes(controls_.take());
    return out.take();
}

}  // namespace

Bytes dialog(Reader& in, Heading& heading) { return Dialog(in, heading, false).run(); }
Bytes dialog_ex(Reader& in, Heading& heading) { return Dialog(in, heading, true).run(); }

}  // namespace cb::build::rc
