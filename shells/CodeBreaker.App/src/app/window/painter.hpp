// app/window/painter.hpp -- the CodeBreaker window drawn.
//
// One Painter draws the whole window from a Model and its Layout onto a Canvas (canvas.hpp): the window's own and a picture's
// (`codebreaker app --screenshot`) go through the same code, so the screenshots show what the window draws.
#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "app/window/canvas.hpp"
#include "app/window_layout.hpp"

namespace cb::app::window {

// What the system says the window should look like.
struct Appearance {
    bool dark = false;
    std::uint32_t accent = 0;           // 0xRRGGBB of the filled-accent colour for this theme; 0: the design's default
    bool backdrop = false;              // the Mica backdrop is behind the window: the background is left transparent
    bool rounded_corners = false;       // draw the window's own rounded outline (a screenshot has no window manager to do it)
};

class Painter {
public:
    Painter();
    // False when this computer has nothing to draw with.
    bool ok() const { return graphics_ != nullptr; }
    Graphics& graphics() const { return *graphics_; }
    bool has_icon_font() const { return graphics_->has_icon_font(); }

    // Draw everything, between the canvas's begin() and end().
    void paint(Canvas* canvas, const Model& model, const Layout& layout, const Appearance& look);

    // The width of `text` in `size` DIPs of the body font: for the layouts that need to fit (the output path).
    float measure(const std::wstring& text, float size, bool semibold) const;

private:
    std::unique_ptr<Graphics> graphics_;
};

// UTF-8 to the system's wide text (UTF-16 on Windows, else UTF-32) and back.
std::wstring widen(const std::string& utf8);
std::string narrow(const std::wstring& wide);

}  // namespace cb::app::window
