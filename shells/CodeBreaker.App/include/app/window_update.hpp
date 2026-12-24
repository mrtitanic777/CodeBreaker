// app/window_update.hpp -- the box that says a newer CodeBreaker is out, over the window: what it holds, where its parts are and what a point is over.
// No window and no operating-system API (window_update_test.cpp); the events are in window_win_update.cpp, the drawing in window_render_win.cpp.
#pragma once

#include <string>
#include <vector>

#include "app/window_layout.hpp"

namespace cb::app::window {

enum class UpdateButton { None, Install, Skip, Later, Page, Stop, Close, Restart };

// The buttons of a phase, in the order Tab visits them; the first is what Enter does.
std::vector<UpdateButton> update_buttons(const UpdateBox& box);
std::string update_button_text(UpdateButton button);
// The next button from `from`, going round.
UpdateButton update_next_button(const UpdateBox& box, UpdateButton from, bool backwards);

struct UpdateLayout {
    Rect box, title, subtitle, heading, bar;   // bar: the progress bar (w = 0: none)
    struct Line {
        std::string text;
        Rect at;
        bool bullet = false;           // the first line of a note
    };
    std::vector<Line> lines;           // the notes or the message, broken into lines
    struct Button {
        UpdateButton button = UpdateButton::None;
        Rect at;
    };
    std::vector<Button> buttons;
};
UpdateLayout compute_update_layout(const Layout& shell, const UpdateBox& box);
UpdateButton update_button_at(const UpdateLayout& layout, float x, float y);

// `text` broken at spaces into lines of at most `most` characters (a longer word gets a line of its own, cut).
std::vector<std::string> update_wrap(const std::string& text, std::size_t most);

}  // namespace cb::app::window
