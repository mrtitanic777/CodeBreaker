// app/window_update.cpp -- the update box: its buttons and where everything sits.
#include "app/window_update.hpp"

#include <algorithm>

namespace cb::app::window {

namespace {

constexpr float kWuWidth = 580, kWuPadding = 24, kWuLine = 21, kWuButton = 32, kWuGap = 8;
constexpr float kWuCharacter = 7.0f;   // a little more than an average letter at 14 px: a line never reaches past its place

// Characters, not bytes, of UTF-8.
std::size_t wu_length(std::string_view s) {
    return static_cast<std::size_t>(std::count_if(s.begin(), s.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

float wu_button_width(UpdateButton b) { return std::max(96.0f, 32 + 7.5f * static_cast<float>(update_button_text(b).size())); }

}  // namespace

std::vector<std::string> update_wrap(const std::string& text, std::size_t most) {
    std::vector<std::string> lines;
    std::string line;
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t end = std::min(text.find(' ', at), text.size());
        std::string word = text.substr(at, end - at);
        at = end + 1;
        if (word.empty()) continue;
        if (!line.empty() && wu_length(line) + 1 + wu_length(word) > most) {
            lines.push_back(std::move(line));
            line.clear();
        }
        while (wu_length(word) > most) {   // (an address, say)
            std::size_t cut = 0;
            for (std::size_t n = 0; cut < word.size() && n < most; ++n) {
                ++cut;
                while (cut < word.size() && (static_cast<unsigned char>(word[cut]) & 0xC0) == 0x80) ++cut;
            }
            lines.push_back(word.substr(0, cut));
            word.erase(0, cut);
        }
        line += line.empty() ? word : " " + word;
    }
    if (!line.empty()) lines.push_back(std::move(line));
    return lines;
}

std::string update_button_text(UpdateButton button) {
    switch (button) {
        case UpdateButton::Install: return "Update now";
        case UpdateButton::Skip: return "Skip this version";
        case UpdateButton::Later: return "Later";
        case UpdateButton::Page: return "Read more";
        case UpdateButton::Stop: return "Cancel";
        case UpdateButton::Close: return "Close";
        case UpdateButton::Restart: return "Restart";
        case UpdateButton::None: break;
    }
    return {};
}

std::vector<UpdateButton> update_buttons(const UpdateBox& box) {
    switch (box.phase) {
        case UpdateBox::Phase::Asking:
            if (box.can_install) return {UpdateButton::Install, UpdateButton::Later, UpdateButton::Page, UpdateButton::Skip};
            return {UpdateButton::Page, UpdateButton::Later, UpdateButton::Skip};
        case UpdateBox::Phase::Working:
            if (box.can_stop) return {UpdateButton::Stop};
            return {};
        case UpdateBox::Phase::Message: return {UpdateButton::Close};
        case UpdateBox::Phase::Failed: return {UpdateButton::Close, UpdateButton::Page};
        case UpdateBox::Phase::Installed: return {UpdateButton::Restart};
    }
    return {};
}

UpdateButton update_next_button(const UpdateBox& box, UpdateButton from, bool backwards) {
    const std::vector<UpdateButton> all = update_buttons(box);
    if (all.empty()) return UpdateButton::None;
    const auto at = std::find(all.begin(), all.end(), from);
    if (at == all.end()) return all.front();
    const std::size_t i = static_cast<std::size_t>(at - all.begin());
    return all[backwards ? (i + all.size() - 1) % all.size() : (i + 1) % all.size()];
}

UpdateLayout compute_update_layout(const Layout& l, const UpdateBox& box) {
    UpdateLayout u;
    const float w = std::min(kWuWidth, std::max(0.0f, l.width - 2 * kOuterPadding));
    const float x = (l.width - w) / 2, inner_x = x + kWuPadding, inner_w = w - 2 * kWuPadding;
    const float room = l.height - 2 * (kTitleBarHeight + 8);   // the most the box can be high
    const bool notes = box.phase == UpdateBox::Phase::Asking && !box.notes.empty();
    const bool bar = box.phase == UpdateBox::Phase::Working;
    const float above = kWuPadding + 32 + (box.subtitle.empty() ? 0.0f : 24.0f) + (notes ? 14.0f + 24.0f : 10.0f);
    const float below = (bar ? 22.0f : 0.0f) + 18 + kWuButton + kWuPadding;

    const float text_x = notes ? 18.0f : 0.0f;
    const std::size_t most = static_cast<std::size_t>(std::max(10.0f, (inner_w - text_x) / kWuCharacter));
    const std::size_t fit = static_cast<std::size_t>(std::max(1.0f, (room - above - below) / kWuLine));
    if (notes) {
        for (const std::string& note : box.notes) {
            bool first = true;
            for (std::string& line : update_wrap(note, most)) {
                u.lines.push_back({std::move(line), {}, first});
                first = false;
            }
        }
    } else {
        for (std::string& line : update_wrap(box.message, most)) u.lines.push_back({std::move(line), {}, false});
    }
    if (u.lines.size() > fit) {   // whole notes only, and that there are more
        std::size_t keep = fit - 1;
        while (keep > 0 && !u.lines[keep].bullet && notes) --keep;
        u.lines.resize(keep);
        u.lines.push_back({"More is on the release's page.", {}, false});
    }

    const float h = above + kWuLine * static_cast<float>(u.lines.size()) + below;
    const float y = std::max(kTitleBarHeight + 8, (l.height - h) / 2);
    u.box = {x, y, w, h};
    float cy = y + kWuPadding;
    u.title = {inner_x, cy, inner_w, 28};
    cy += 32;
    if (!box.subtitle.empty()) {
        u.subtitle = {inner_x, cy, inner_w, 20};
        cy += 24;
    }
    if (notes) {
        cy += 14;
        u.heading = {inner_x, cy, inner_w, 20};
        cy += 24;
    } else {
        cy += 10;
    }
    for (UpdateLayout::Line& line : u.lines) {
        line.at = {inner_x + text_x, cy, inner_w - text_x, kWuLine};
        cy += kWuLine;
    }
    if (bar) u.bar = {inner_x, cy + 10, inner_w, 4};

    // Skip this version stands apart at the left; the others from the right, the first of them outermost.
    const float by = u.box.bottom() - kWuPadding - kWuButton;
    float right = u.box.right() - kWuPadding;
    for (const UpdateButton b : update_buttons(box)) {
        const float bw = wu_button_width(b);
        if (b == UpdateButton::Skip) {
            u.buttons.push_back({b, {inner_x, by, bw, kWuButton}});
            continue;
        }
        u.buttons.push_back({b, {right - bw, by, bw, kWuButton}});
        right -= bw + kWuGap;
    }
    return u;
}

UpdateButton update_button_at(const UpdateLayout& layout, float x, float y) {
    for (const UpdateLayout::Button& b : layout.buttons)
        if (b.at.contains(x, y)) return b.button;
    return UpdateButton::None;
}

}  // namespace cb::app::window
