// app/Posix/window_canvas_cairo.hpp -- the window's canvas (app/window/canvas.hpp) on Linux: Cairo draws, Pango sets the texts.
#pragma once

#include "app/Posix/desktop_libraries.hpp"

#include <cstdint>
#include <memory>
#include <vector>

#include "app/window/canvas.hpp"

namespace cb::app::window {

// What only a window's canvas can do.
class WindowCanvas : public Canvas {
public:
    // The window has this much around what is drawn, in DIPs, where its shadow is; what is drawn starts inside it.
    virtual void set_margin(float margin) = 0;
};

class CairoGraphics : public Graphics {
public:
    // A window's: each frame is drawn in memory and copied to the window at its end.
    virtual std::unique_ptr<WindowCanvas> window_canvas(Display* display, ::Window window, Visual* visual, unsigned width, unsigned height) = 0;
    // A picture_canvas's pixels, 0xAARRGGBB, row by row.
    virtual std::vector<std::uint32_t> pixels(const Canvas& picture) const = 0;
};

}  // namespace cb::app::window
