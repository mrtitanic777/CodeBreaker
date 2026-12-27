// app/window/icons.cpp -- the window's icons drawn with lines, for a system without Windows' icon font (Windows before 10, and Linux). Each is known by its code in Segoe Fluent Icons and is drawn here on a grid of 20 by 20.
#include "app/window/canvas.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace cb::app::window {

namespace {

struct Pen {
    Canvas& canvas;
    float x, y, unit, width;

    PointF at(float px, float py) const { return PointF(x + px * unit, y + py * unit); }
    // The points joined by straight lines: {x0, y0, x1, y1, ...}.
    Path shape(std::initializer_list<float> points, bool closed) const {
        Path path;
        for (const float* p = points.begin(); p + 1 < points.end(); p += 2) {
            const PointF to = at(p[0], p[1]);
            if (path.figures.empty()) path.from(to.x, to.y);
            else path.line(to.x, to.y);
        }
        if (closed) path.close();
        return path;
    }
    void line(std::initializer_list<float> points) const { canvas.draw_path(shape(points, false), width); }
    void outline(std::initializer_list<float> points) const { canvas.draw_path(shape(points, true), width); }
    void solid(std::initializer_list<float> points) const { canvas.fill_path(shape(points, true)); }
    // The points joined with their corners rounded: `round` is how far from each point the curve begins.
    void rounded(std::span<const float> points, float round, bool closed) const {
        const std::size_t count = points.size() / 2;
        const auto point = [&](std::size_t i) { return PointF(points[i % count * 2], points[i % count * 2 + 1]); };
        const auto toward = [&](PointF from, PointF to) {
            const float length = std::hypot(to.x - from.x, to.y - from.y), part = length > 0 ? std::min(0.5f, round / length) : 0;
            return PointF(from.x + (to.x - from.x) * part, from.y + (to.y - from.y) * part);
        };
        Path path;
        const auto add = [&](PointF q) {
            const PointF to = at(q.x, q.y);
            if (path.figures.empty()) path.from(to.x, to.y);
            else path.line(to.x, to.y);
        };
        for (std::size_t i = 0; i < count; ++i) {
            const PointF corner = point(i);
            if (!closed && (i == 0 || i + 1 == count)) {
                add(corner);
                continue;
            }
            const PointF a = toward(corner, point(i + count - 1)), b = toward(corner, point(i + 1));
            constexpr int kSteps = 6;
            for (int step = 0; step <= kSteps; ++step) {
                const float t = static_cast<float>(step) / kSteps, u = 1 - t;
                add(PointF(u * u * a.x + 2 * u * t * corner.x + t * t * b.x, u * u * a.y + 2 * u * t * corner.y + t * t * b.y));
            }
        }
        if (closed) path.close();
        canvas.draw_path(path, width);
    }
    void soft_line(std::initializer_list<float> points, float round) const { rounded(std::span(points.begin(), points.size()), round, false); }
    void soft_outline(std::initializer_list<float> points, float round) const { rounded(std::span(points.begin(), points.size()), round, true); }
    void circle(float cx, float cy, float r) const { canvas.draw_ellipse(at(cx, cy), r * unit, r * unit, width); }
    void dot(float cx, float cy, float r) const { canvas.fill_ellipse(at(cx, cy), r * unit, r * unit); }
    void arc(float cx, float cy, float r, float from, float to) const { canvas.draw_arc(at(cx, cy), r * unit, from, to, width); }
    EdgesF box(float x0, float y0, float x1, float y1) const {
        const PointF a = at(x0, y0), b = at(x1, y1);
        return EdgesF(a.x, a.y, b.x, b.y);
    }
};

}  // namespace

bool draw_icon(Canvas& canvas, wchar_t code, const EdgesF& r, float size) {
    const float unit = size / 20.0f;
    const Pen p{canvas, (r.left + r.right - size) / 2, (r.top + r.bottom - size) / 2, unit, std::max(1.0f, size / 15.0f)};
    switch (code) {
        case L'\xE70D': p.line({3, 7, 10, 14, 17, 7}); return true;     // chevrons: down, up, right
        case L'\xE70E': p.line({3, 13, 10, 6, 17, 13}); return true;
        case L'\xE76C': p.line({7, 3, 14, 10, 7, 17}); return true;
        case L'\x25B8': p.solid({6, 4, 15, 10, 6, 16}); return true;    // small triangles
        case L'\x25B4': p.solid({5, 13, 10, 7, 15, 13}); return true;
        case L'\x25BE': p.solid({5, 7, 10, 13, 15, 7}); return true;
        case L'\x25C2': p.solid({14, 4, 5, 10, 14, 16}); return true;
        case L'\xE710': p.line({10, 2, 10, 18}); p.line({2, 10, 18, 10}); return true;   // plus
        case L'\xE711':                                                                  // cancel, and the title bar's close
        case L'\xE8BB': p.line({1, 1, 19, 19}); p.line({19, 1, 1, 19}); return true;
        case L'\xE921': p.line({1, 9.5f, 19, 9.5f}); return true;                         // the title bar's minimize, maximize, restore
        case L'\xE922': p.soft_outline({1, 1, 19, 1, 19, 19, 1, 19}, 2.5f); return true;
        case L'\xE923': p.soft_outline({1, 5, 15, 5, 15, 19, 1, 19}, 2.5f); p.soft_line({5, 1, 19, 1, 19, 15}, 4.5f); return true;
        case L'\xE713':                                                                  // settings: a cogwheel
            p.circle(10, 10, 2.9f);
            {
                constexpr int kTeeth = 6;
                std::array<float, kTeeth * 8> edge{};
                for (int i = 0; i < kTeeth * 4; ++i) {   // each tooth: up, along its top, down, along the gap
                    constexpr std::array<float, 4> kTurn = {-0.31f, -0.19f, 0.19f, 0.31f};
                    const float angle = (static_cast<float>(i / 4) + kTurn[static_cast<std::size_t>(i % 4)]) * 6.2831853f / kTeeth;
                    const float radius = i % 4 == 0 || i % 4 == 3 ? 6.8f : 9.3f;
                    edge[static_cast<std::size_t>(i) * 2] = 10 + radius * std::sin(angle);
                    edge[static_cast<std::size_t>(i) * 2 + 1] = 10 - radius * std::cos(angle);
                }
                p.rounded(edge, 1.2f, true);
            }
            return true;
        case L'\xE71A': p.outline({4, 4, 16, 4, 16, 16, 4, 16}); return true;            // stop
        case L'\xE768': p.outline({5, 3, 16.5f, 10, 5, 17}); return true;                // play
        case L'\xE71C': p.line({2, 5.5f, 18, 5.5f}); p.line({5, 10, 15, 10}); p.line({8, 14.5f, 12, 14.5f}); return true;   // filter
        case L'\xE721': p.circle(8.2f, 8.2f, 6.4f); p.line({12.9f, 12.9f, 18.6f, 18.6f}); return true;                       // search
        case L'\xE72B': p.line({18, 10, 2.5f, 10}); p.line({9, 3.5f, 2.5f, 10, 9, 16.5f}); return true;                     // back
        case L'\xE72C': p.arc(10, 10, 7, 60, 360); p.line({16.4f, 2.4f, 16.4f, 6.8f, 12, 6.8f}); return true;               // again
        case L'\xE73E': p.line({2.5f, 10.5f, 7.5f, 15.5f, 17.5f, 5}); return true;                                          // check mark
        case L'\xE756':                                                                                                    // console
            canvas.draw_rectangle(p.box(1.5f, 2.5f, 18.5f, 17.5f), 2.5f * unit, p.width);
            p.line({1.5f, 6.5f, 18.5f, 6.5f});
            p.line({5, 8.6f, 7.6f, 11, 5, 13.4f});
            p.line({10, 13.4f, 14, 13.4f});
            return true;
        case L'\xE7BA': p.outline({10, 2, 18.8f, 17.5f, 1.2f, 17.5f}); p.line({10, 7.5f, 10, 12.5f}); p.dot(10, 14.9f, 0.95f); return true;   // warning
        case L'\xEA39': p.circle(10, 10, 8); p.line({7, 7, 13, 13}); p.line({13, 7, 7, 13}); return true;                                     // error
        case L'\xE7FC':                                                                                                                      // game controller
            canvas.draw_rectangle(p.box(1, 5, 19, 15), 4.8f * unit, p.width);
            p.line({6, 7.8f, 6, 12.2f});
            p.line({3.8f, 10, 8.2f, 10});
            p.dot(12.8f, 11.4f, 1.1f);
            p.dot(15.4f, 8.6f, 1.1f);
            return true;
        case L'\xE8B7': p.soft_outline({1.2f, 3, 7.5f, 3, 10, 5.5f, 18.8f, 5.5f, 18.8f, 17, 1.2f, 17}, 2); return true;                          // folder
        case L'\xE838': p.soft_line({3, 17, 1.2f, 15.5f, 1.2f, 2.5f, 7.5f, 2.5f, 9.8f, 5, 16.6f, 5, 16.6f, 8}, 2); p.soft_outline({1.6f, 17.5f, 4.6f, 8, 19, 8, 16.2f, 17.5f}, 2); return true;   // open folder
        case L'\xE8A5':                                                                                                                      // documents
        case L'\xE7C3':
        case L'\xE8E5':
            if (code == L'\xE8E5') {   // (to open one: an arrow in a ring over its corner)
                p.soft_line({4.2f, 8.5f, 4.2f, 1, 11.5f, 1, 17.2f, 6.7f, 17.2f, 19, 12, 19}, 1.8f);
                p.circle(5.4f, 14.4f, 4.6f);
                p.line({3.7f, 16.1f, 7, 12.8f});
                p.line({4.2f, 12.7f, 7.1f, 12.7f, 7.1f, 15.6f});
            } else p.soft_outline({3.2f, 1, 11, 1, 16.8f, 6.8f, 16.8f, 19, 3.2f, 19}, 1.8f);
            p.soft_line({11, 1, 11, 6.8f, 16.8f, 6.8f}, 1.6f);
            return true;
        case L'\xE8C8': p.soft_outline({6.8f, 1, 18, 1, 18, 15, 6.8f, 15}, 2.6f); p.soft_line({4.4f, 5, 2.2f, 5.8f, 2.2f, 19, 12, 19, 13.4f, 17.2f}, 2.4f); return true;       // copy
        case L'\xE898': p.line({10, 14, 10, 2}); p.line({5, 7, 10, 2, 15, 7}); p.line({3, 17.5f, 17, 17.5f}); return true;                    // take in
        case L'\xE8B5': p.line({0.4f, 10, 15.2f, 10}); p.line({9.2f, 4, 15.2f, 10, 9.2f, 16}); p.line({19.4f, 3.2f, 19.4f, 16.8f}); return true;   // convert: an arrow to a line
        case L'\xE90F': {                                                                                                                    // tools: a spanner
            // the jaw's opening at the top right, its round head, and the handle to a round end at the bottom left
            std::array<float, 2 * 21> edge{};
            std::size_t n = 0;
            const auto add = [&](float ex, float ey) { edge[n++] = ex; edge[n++] = ey; };
            const auto round_part = [&](float cx, float cy, float radius, float from, float to, int steps) {
                for (int i = 0; i <= steps; ++i) {
                    const float a = (from + (to - from) * static_cast<float>(i) / static_cast<float>(steps)) * 3.14159265f / 180;
                    add(cx + radius * std::cos(a), cy + radius * std::sin(a));
                }
            };
            round_part(13.6f, 6.4f, 5.7f, -20, 105, 6);     // the head, clockwise from the opening's lower tip to the handle
            round_part(3.6f, 16.4f, 2.6f, 45, 225, 4);      // the handle's end
            round_part(13.6f, 6.4f, 5.7f, 165, 290, 6);     // back at the head
            add(11.9f, 5.0f);
            add(15.0f, 8.1f);
            p.rounded(std::span(edge).first(n), 0.8f, true);
            return true;
        }
        case L'\xE943':                                                                                                                      // code: braces
            p.line({7.5f, 3, 5, 3.6f, 5, 8.6f, 2.8f, 10, 5, 11.4f, 5, 16.4f, 7.5f, 17});
            p.line({12.5f, 3, 15, 3.6f, 15, 8.6f, 17.2f, 10, 15, 11.4f, 15, 16.4f, 12.5f, 17});
            return true;
        case L'\xE945': p.outline({11.5f, 1.5f, 4.5f, 11, 9.3f, 11, 7.8f, 18.5f, 15.5f, 8.2f, 10.4f, 8.2f}); return true;                     // attached: a bolt
        case L'\xE9D9': p.line({1, 10, 5.5f, 10, 8, 3.5f, 12, 16.5f, 14.5f, 10, 19, 10}); return true;                                       // checked: a pulse
        case L'\xECA5':                                                                                                                      // board: tiles
            canvas.draw_rectangle(p.box(1.8f, 1.8f, 10.8f, 8.4f), 1.8f * unit, p.width);
            canvas.draw_rectangle(p.box(14, 1.8f, 18.2f, 8.4f), 1.8f * unit, p.width);
            canvas.draw_rectangle(p.box(1.8f, 11.6f, 6, 18.2f), 1.8f * unit, p.width);
            canvas.draw_rectangle(p.box(9.2f, 11.6f, 18.2f, 18.2f), 1.8f * unit, p.width);
            return true;
        default: return false;
    }
}

}  // namespace cb::app::window
