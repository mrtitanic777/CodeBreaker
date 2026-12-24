// Tests of the update box (window_update.hpp): its buttons, its lines and that everything has its place.
#include "app/window_update.hpp"

#include "core/testing.hpp"

namespace cb::app::window {
namespace {

UpdateBox wt_box(std::size_t notes) {
    UpdateBox b;
    b.open = b.can_install = true;
    b.phase = UpdateBox::Phase::Asking;
    b.title = "CodeBreaker 4.1.0 is out";
    b.subtitle = "You have 4.0.0.";
    for (std::size_t i = 0; i < notes; ++i) b.notes.push_back("Decompiler: Loops with two exits come back as loops, and a switch keeps the order that its cases had in the original program.");
    return b;
}

CB_TEST("app.window_update.text_is_broken_at_spaces_and_a_long_word_is_cut", [] {
    CB_CHECK(update_wrap("one two  three", 7) == (std::vector<std::string>{"one two", "three"}));
    CB_CHECK(update_wrap("a https://example", 8) == (std::vector<std::string>{"a", "https://", "example"}));
    CB_CHECK(update_wrap("\xC3\xA9\xC3\xA9\xC3\xA9", 2) == (std::vector<std::string>{"\xC3\xA9\xC3\xA9", "\xC3\xA9"}));
    CB_CHECK(update_wrap("", 9).empty());
});

CB_TEST("app.window_update.the_buttons_are_those_of_the_phase_and_tab_goes_round", [] {
    UpdateBox b = wt_box(1);
    CB_CHECK(update_buttons(b).front() == UpdateButton::Install);
    CB_CHECK(update_next_button(b, UpdateButton::Install, true) == UpdateButton::Skip);
    CB_CHECK(update_next_button(b, UpdateButton::Skip, false) == UpdateButton::Install);
    b.can_install = false;
    CB_CHECK(update_buttons(b).front() == UpdateButton::Page);
    b.phase = UpdateBox::Phase::Working;
    CB_CHECK(update_buttons(b).empty() && update_next_button(b, UpdateButton::Stop, false) == UpdateButton::None);
});

CB_TEST("app.window_update.everything_is_inside_the_box_and_the_box_inside_the_window", [] {
    for (const auto& [w, h] : {std::pair{kDefaultWidth, kDefaultHeight}, std::pair{kMinWidth, kMinHeight}}) {
        const Layout shell = compute_layout(View::Idle, w, h, kRailWidth, {});
        for (const std::size_t notes : {std::size_t{0}, std::size_t{3}, std::size_t{40}}) {
            const UpdateLayout u = compute_update_layout(shell, wt_box(notes));
            CB_CHECK(u.box.x >= 0 && u.box.y >= kTitleBarHeight && u.box.right() <= w && u.box.bottom() <= h);
            float bottom = u.subtitle.bottom();
            for (const UpdateLayout::Line& line : u.lines) {
                CB_CHECK(line.at.y >= bottom && line.at.right() <= u.box.right());
                bottom = line.at.bottom();
            }
            CB_CHECK_EQ(u.buttons.size(), 4u);
            for (std::size_t i = 0; i < u.buttons.size(); ++i) {
                const Rect& r = u.buttons[i].at;
                CB_CHECK(r.y >= bottom && r.bottom() <= u.box.bottom() && r.x >= u.box.x && r.right() <= u.box.right());
                for (std::size_t k = 0; k < i; ++k) CB_CHECK(r.right() <= u.buttons[k].at.x || u.buttons[k].at.right() <= r.x);
                CB_CHECK(update_button_at(u, r.x + 5, r.y + 5) == u.buttons[i].button);
            }
            if (notes == 40) CB_CHECK(u.lines.back().text.starts_with("More is") && !u.lines.back().bullet);
        }
    }
});

}  // namespace
}  // namespace cb::app::window
