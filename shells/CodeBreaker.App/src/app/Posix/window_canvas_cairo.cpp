// cb-unity: alone
// app/Posix/window_canvas_cairo.cpp -- see window_canvas_cairo.hpp.
//
// The design's fonts are Windows' (Segoe UI, Cascadia Mono). Where they are not installed the nearest of what this computer has stands in;
// Pango takes characters a font lacks from the others.
#include "app/Posix/window_canvas_cairo.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "app/window/painter.hpp"

namespace cb::app::window {

namespace {

constexpr double kTurn = 6.283185307179586;

// The texts: the fonts chosen, and one Pango layout that every text is set with.
class Texts {
public:
    Texts(const CairoLibrary& cairo, const PangoLibrary& pango) : cairo_(cairo), pango_(pango) {
        context_ = pango_.font_map_create_context(pango_.cairo_font_map_get_default());
        cairo_font_options_t* options = cairo_.font_options_create();
        cairo_.font_options_set_antialias(options, CAIRO_ANTIALIAS_GRAY);
        cairo_.font_options_set_hint_style(options, CAIRO_HINT_STYLE_NONE);
        cairo_.font_options_set_hint_metrics(options, CAIRO_HINT_METRICS_OFF);   // (a text is as wide at every scale)
        pango_.cairo_context_set_font_options(context_, options);
        cairo_.font_options_destroy(options);
        layout_ = pango_.layout_new(context_);
        find_families();
        families_[0] = pick({"Segoe UI Variable Text", "Segoe UI", "Selawik", "Inter", "Noto Sans", "Open Sans", "Ubuntu Sans", "Ubuntu", "Cantarell", "DejaVu Sans"}, "sans-serif");
        families_[1] = pick({"Segoe UI Variable Display", "Segoe UI", "Selawik", "Inter Display", "Inter", "Noto Sans", "Open Sans", "Ubuntu Sans", "Ubuntu", "Cantarell", "DejaVu Sans"}, "sans-serif");
        families_[2] = families_[0];   // (icons are drawn with lines: icons.cpp)
        families_[3] = pick({"Cascadia Mono", "Consolas", "JetBrains Mono", "Ubuntu Sans Mono", "Ubuntu Mono", "Noto Sans Mono", "DejaVu Sans Mono", "Liberation Mono"}, "monospace");
    }
    ~Texts() {
        for (const auto& [key, font] : fonts_) pango_.font_description_free(font);
        pango_.unref(layout_);
        pango_.unref(context_);
    }
    Texts(const Texts&) = delete;
    Texts& operator=(const Texts&) = delete;

    // The layout, holding `text` on one line.
    PangoLayout* set(const std::string& text, int font, float size, int weight) {
        pango_.layout_set_attributes(layout_, nullptr);
        pango_.layout_set_width(layout_, -1);
        pango_.layout_set_ellipsize(layout_, PANGO_ELLIPSIZE_NONE);
        pango_.layout_set_alignment(layout_, PANGO_ALIGN_LEFT);
        pango_.layout_set_font_description(layout_, description(font, size, weight));
        pango_.layout_set_text(layout_, text.data(), static_cast<int>(text.size()));
        return layout_;
    }
    PangoContext* context() const { return context_; }

    float measure(const std::string& text, int font, float size, int weight) {
        PangoRectangle box{};
        pango_.layout_get_extents(set(text, font, size, weight), nullptr, &box);
        return static_cast<float>(box.width) / PANGO_SCALE;
    }

private:
    void find_families() {
        PangoFontFamily** all = nullptr;
        int count = 0;
        pango_.context_list_families(context_, &all, &count);
        for (int i = 0; i < count; ++i) installed_.insert(pango_.font_family_get_name(all[i]));
        pango_.free(all);
    }
    std::string pick(std::initializer_list<const char*> names, const char* otherwise) const {
        for (const char* n : names)
            if (installed_.contains(n)) return n;
        return otherwise;
    }
    const PangoFontDescription* description(int font, float size, int weight) {
        PangoFontDescription*& d = fonts_[{font, static_cast<int>(std::lround(size * 100)), weight}];
        if (d == nullptr) {
            d = pango_.font_description_new();
            pango_.font_description_set_family(d, families_[font].c_str());
            pango_.font_description_set_absolute_size(d, static_cast<double>(size) * PANGO_SCALE);
            pango_.font_description_set_weight(d, static_cast<PangoWeight>(weight));
        }
        return d;
    }

    const CairoLibrary& cairo_;
    const PangoLibrary& pango_;
    PangoContext* context_ = nullptr;
    PangoLayout* layout_ = nullptr;
    std::set<std::string> installed_;
    std::string families_[4];
    std::map<std::tuple<int, int, int>, PangoFontDescription*> fonts_;
};

class CairoCanvas final : public WindowCanvas {
public:
    // `window`: the surface each frame is copied to (owned), or nullptr for a picture.
    CairoCanvas(const CairoLibrary& cairo, const PangoLibrary& pango, Texts& texts, cairo_surface_t* window, unsigned width, unsigned height)
        : c_(cairo), p_(pango), texts_(texts), window_(window) {
        resize(width, height);
    }
    ~CairoCanvas() override {
        stop();
        c_.surface_destroy(picture_);
        if (window_ != nullptr) c_.surface_destroy(window_);
    }

    void resize(unsigned width, unsigned height) override {
        stop();
        if (picture_ != nullptr) c_.surface_destroy(picture_);
        width_ = static_cast<int>(width);
        height_ = static_cast<int>(height);
        picture_ = c_.image_surface_create(CAIRO_FORMAT_ARGB32, width_, height_);
        if (window_ != nullptr) c_.xlib_surface_set_size(window_, width_, height_);
    }
    bool ok() const { return c_.surface_status(picture_) == CAIRO_STATUS_SUCCESS; }

    void begin(float scale) override {
        stop();
        cr_ = c_.create(picture_);
        c_.scale(cr_, scale, scale);
        c_.translate(cr_, margin_, margin_);
        scale_ = scale;
        p_.cairo_update_context(cr_, texts_.context());
        groups_.clear();
    }
    bool end() override {
        const bool drawn = cr_ != nullptr && c_.status(cr_) == CAIRO_STATUS_SUCCESS;
        stop();
        c_.surface_flush(picture_);
        if (!drawn || window_ == nullptr) return drawn;
        cairo_t* copy = c_.create(window_);
        c_.set_operator(copy, CAIRO_OPERATOR_SOURCE);
        c_.set_source_surface(copy, picture_, 0, 0);
        c_.paint(copy);
        const bool copied = c_.status(copy) == CAIRO_STATUS_SUCCESS;
        c_.destroy(copy);
        c_.surface_flush(window_);
        return copied;
    }

    void clear() override {
        c_.save(cr_);
        c_.set_operator(cr_, CAIRO_OPERATOR_CLEAR);
        c_.paint(cr_);
        c_.restore(cr_);
        if (margin_ > 0) shadow();
    }
    void set_margin(float margin) override { margin_ = margin; }
    std::vector<std::uint32_t> pixels() const {
        std::vector<std::uint32_t> out;
        const unsigned char* data = c_.image_surface_get_data(picture_);
        const int stride = c_.image_surface_get_stride(picture_);
        for (int y = 0; y < height_; ++y) {
            const auto* row = reinterpret_cast<const std::uint32_t*>(data + static_cast<std::ptrdiff_t>(y) * stride);
            out.insert(out.end(), row, row + width_);
        }
        return out;
    }
    void set_color(ColorF color) override { color_ = color; }

    void fill_rectangle(const EdgesF& r, float radius) override {
        outline(r, radius);
        fill();
    }
    void draw_rectangle(const EdgesF& r, float radius, float width, Dashes dashes) override {
        outline(r, radius);
        if (dashes) {
            const double pattern[2] = {static_cast<double>(dashes.on * width), static_cast<double>(dashes.off * width)};
            c_.set_dash(cr_, pattern, 2, 0);
        }
        stroke(width);
        c_.set_dash(cr_, nullptr, 0, 0);
    }
    void fill_ellipse(PointF center, float rx, float ry) override {
        ellipse(center, rx, ry);
        fill();
    }
    void draw_ellipse(PointF center, float rx, float ry, float width) override {
        ellipse(center, rx, ry);
        stroke(width);
    }
    void draw_line(PointF a, PointF b, float width) override {
        c_.new_path(cr_);
        c_.move_to(cr_, a.x, a.y);
        c_.line_to(cr_, b.x, b.y);
        stroke(width);
    }
    void draw_arc(PointF center, float radius, float from, float to, float width) override {
        const auto angle = [](float degrees) { return (static_cast<double>(degrees) - 90) / 360 * kTurn; };
        c_.new_path(cr_);
        c_.arc(cr_, center.x, center.y, radius, angle(from), angle(to));
        stroke(width);
    }
    void draw_path(const Path& path, float width) override {
        add(path);
        stroke(width);
    }
    void fill_path(const Path& path) override {
        add(path);
        fill();
    }

    void draw_text(const std::wstring& text, const TextStyle& style, const EdgesF& r) override {
        const float width = r.right - r.left, height = r.bottom - r.top;
        if (text.empty() || width <= 0 || height <= 0) return;
        PangoLayout* layout = texts_.set(narrow(text), style.font, style.size, style.weight);
        // (half a DIP more than the place: a text measured and then given just its width is not cut by a rounding)
        p_.layout_set_width(layout, static_cast<int>(std::ceil((width + 0.5f) * PANGO_SCALE)));
        p_.layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
        if (!style.wrap) p_.layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
        p_.layout_set_alignment(layout, style.align == TextAlign::Center ? PANGO_ALIGN_CENTER : style.align == TextAlign::Trailing ? PANGO_ALIGN_RIGHT : PANGO_ALIGN_LEFT);
        PangoRectangle box{};
        p_.layout_get_extents(layout, nullptr, &box);
        const float used = static_cast<float>(box.height) / PANGO_SCALE;
        const float y = style.vertical == VerticalAlign::Center ? r.top + (height - used) / 2 : style.vertical == VerticalAlign::Bottom ? r.bottom - used : r.top;
        c_.save(cr_);
        c_.new_path(cr_);
        // (a line of a font taller than the design's may stand out of its place a little; lines that wrap may not)
        const float over = style.wrap ? 0.0f : std::clamp((used - height) / 2, 0.0f, 4.0f);
        c_.rectangle(cr_, r.left, r.top - over, width + 0.5, height + 2 * over);
        c_.clip(cr_);
        ink();
        c_.move_to(cr_, r.left, y);
        p_.cairo_show_layout(cr_, layout);
        c_.restore(cr_);
    }

    void draw_code(const std::wstring& line, float size, PointF at, const std::vector<TextRun>& runs) override {
        if (line.empty()) return;
        std::string text;
        std::vector<guint> byte_of;   // where each character starts in `text`
        byte_of.reserve(line.size() + 1);
        for (const wchar_t c : line) {
            byte_of.push_back(static_cast<guint>(text.size()));
            text += narrow(std::wstring(1, c));
        }
        byte_of.push_back(static_cast<guint>(text.size()));
        PangoLayout* layout = texts_.set(text, 3, size, kNormalWeight);
        PangoAttrList* list = p_.attr_list_new();
        for (const TextRun& run : runs) {
            const std::size_t from = std::min<std::size_t>(run.start, line.size()), to = std::min(line.size(), from + run.length);
            if (from >= to) continue;
            const auto add = [&](PangoAttribute* a) {
                a->start_index = byte_of[from];
                a->end_index = byte_of[to];
                p_.attr_list_insert(list, a);
            };
            const auto part = [](float v) { return static_cast<guint16>(std::lround(std::clamp(v, 0.0f, 1.0f) * 65535)); };
            add(p_.attr_foreground_new(part(run.color.r), part(run.color.g), part(run.color.b)));
            if (run.color.a < 1) add(p_.attr_foreground_alpha_new(std::max<guint16>(1, part(run.color.a))));
            if (run.bold) add(p_.attr_weight_new(PANGO_WEIGHT_SEMIBOLD));
        }
        p_.layout_set_attributes(layout, list);
        p_.attr_list_unref(list);
        ink();
        c_.move_to(cr_, at.x, at.y);
        p_.cairo_show_layout(cr_, layout);
    }

    void push_clip(const EdgesF& r, float radius) override {
        c_.save(cr_);
        outline(r, radius);
        if (radius <= 0) c_.set_antialias(cr_, CAIRO_ANTIALIAS_NONE);   // (a straight edge is on whole pixels)
        c_.clip(cr_);
        c_.set_antialias(cr_, CAIRO_ANTIALIAS_DEFAULT);
        groups_.push_back(-1);
    }
    void push_alpha(float alpha) override {
        c_.push_group(cr_);
        groups_.push_back(alpha);
    }
    void pop() override {
        if (groups_.back() < 0) c_.restore(cr_);
        else {
            c_.pop_group_to_source(cr_);
            c_.paint_with_alpha(cr_, groups_.back());
        }
        groups_.pop_back();
    }

    bool save_png(const std::string& file) override { return c_.surface_write_to_png(picture_, file.c_str()) == CAIRO_STATUS_SUCCESS; }

private:
    // Rings around the window, each fainter than the one inside it, and a little lower than the window as Windows' own are.
    void shadow() {
        const float width = static_cast<float>(width_) / scale_ - 2 * margin_, height = static_cast<float>(height_) / scale_ - 2 * margin_;
        const ColorF before = color_;
        constexpr float kDrop = 2;
        for (float at = 0.5f; at < margin_ - kDrop; at += 1) {
            const float left = 1 - at / (margin_ - kDrop);
            color_ = ColorF(0, 0, 0, 0.16f * left * left * left);
            outline(EdgesF(-at, -at + kDrop, width + at, height + at + kDrop), kCardRadius + at);
            stroke(1);
        }
        color_ = ColorF(0, 0, 0, 0.22f);   // (the thin line at the window's edge)
        outline(EdgesF(-0.5f, -0.5f, width + 0.5f, height + 0.5f), kCardRadius + 0.5f);
        stroke(1);
        color_ = before;
    }
    void stop() {
        if (cr_ != nullptr) c_.destroy(cr_);
        cr_ = nullptr;
    }
    void ink() { c_.set_source_rgba(cr_, color_.r, color_.g, color_.b, color_.a); }
    void fill() {
        ink();
        c_.fill(cr_);
    }
    void stroke(float width) {
        ink();
        c_.set_line_width(cr_, width);
        c_.stroke(cr_);
    }
    void outline(const EdgesF& r, float radius) {
        const double w = r.right - r.left, h = r.bottom - r.top, k = std::min({static_cast<double>(radius), w / 2, h / 2});
        c_.new_path(cr_);
        if (k <= 0) {
            c_.rectangle(cr_, r.left, r.top, w, h);
            return;
        }
        c_.arc(cr_, r.right - k, r.top + k, k, -kTurn / 4, 0);
        c_.arc(cr_, r.right - k, r.bottom - k, k, 0, kTurn / 4);
        c_.arc(cr_, r.left + k, r.bottom - k, k, kTurn / 4, kTurn / 2);
        c_.arc(cr_, r.left + k, r.top + k, k, kTurn / 2, kTurn * 3 / 4);
        c_.close_path(cr_);
    }
    void ellipse(PointF center, float rx, float ry) {
        c_.new_path(cr_);
        if (rx <= 0 || ry <= 0) return;
        c_.save(cr_);
        c_.translate(cr_, center.x, center.y);
        c_.scale(cr_, rx, ry);
        c_.arc(cr_, 0, 0, 1, 0, kTurn);
        c_.close_path(cr_);
        c_.restore(cr_);
    }
    void add(const Path& path) {
        c_.new_path(cr_);
        for (const Path::Figure& f : path.figures) {
            c_.move_to(cr_, f.start.x, f.start.y);
            for (const Path::Step& s : f.steps) {
                if (s.curve) c_.curve_to(cr_, s.control1.x, s.control1.y, s.control2.x, s.control2.y, s.to.x, s.to.y);
                else c_.line_to(cr_, s.to.x, s.to.y);
            }
            if (f.closed) c_.close_path(cr_);
        }
    }

    const CairoLibrary& c_;
    const PangoLibrary& p_;
    Texts& texts_;
    cairo_surface_t* window_ = nullptr;
    cairo_surface_t* picture_ = nullptr;
    cairo_t* cr_ = nullptr;
    ColorF color_;
    int width_ = 0, height_ = 0;
    float margin_ = 0, scale_ = 1;
    std::vector<float> groups_;   // what pop() ends: a group's alpha, or a clip (-1)
};

class OwnGraphics final : public CairoGraphics {
public:
    OwnGraphics(const CairoLibrary& cairo, const PangoLibrary& pango) : cairo_(cairo), pango_(pango), texts_(cairo, pango) {}

    std::unique_ptr<WindowCanvas> window_canvas(Display* display, ::Window window, Visual* visual, unsigned width, unsigned height) override {
        return made(cairo_.xlib_surface_create(display, window, visual, static_cast<int>(width), static_cast<int>(height)), width, height);
    }
    std::unique_ptr<Canvas> picture_canvas(unsigned width, unsigned height) override { return made(nullptr, width, height); }
    std::vector<std::uint32_t> pixels(const Canvas& picture) const override { return static_cast<const CairoCanvas&>(picture).pixels(); }   // (this class makes no other)
    float measure(const std::wstring& text, int font, float size, int weight) override { return texts_.measure(narrow(text), font, size, weight); }
    bool has_icon_font() const override { return false; }
    bool see_through() const override { return false; }

private:
    std::unique_ptr<CairoCanvas> made(cairo_surface_t* window, unsigned width, unsigned height) {
        auto canvas = std::make_unique<CairoCanvas>(cairo_, pango_, texts_, window, width, height);
        if (!canvas->ok()) return nullptr;
        return canvas;
    }
    const CairoLibrary& cairo_;
    const PangoLibrary& pango_;
    Texts texts_;
};

}  // namespace

std::unique_ptr<Graphics> make_graphics() {
    const CairoLibrary* cairo = cairo_library();
    const PangoLibrary* pango = pango_library();
    if (cairo == nullptr || pango == nullptr) return nullptr;
    return std::make_unique<OwnGraphics>(*cairo, *pango);
}

}  // namespace cb::app::window
