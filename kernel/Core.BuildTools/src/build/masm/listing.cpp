#include "build/masm/listing.hpp"

#include <algorithm>
#include <format>
#include <iterator>
#include <utility>

#include "build/masm/words.hpp"

namespace cb::build::own_masm {

namespace {

constexpr std::size_t kSourceColumn = 32, kLastColumn = 27;     // where the source's text begins, and how far what stands left of it reaches

std::size_t column_after(std::string_view text, std::size_t column = 0) {
    for (const char c : text) column = c == '\t' ? (column / 8 + 1) * 8 : column + 1;
    return column;
}

void fill_to(std::string& line, std::size_t column) {
    std::size_t at = column_after(line);
    for (; (at / 8 + 1) * 8 <= column; at = (at / 8 + 1) * 8) line += '\t';
    if (at < column) line.append(column - at, ' ');
}

// The lines on their pages.
class Pages {
public:
    Pages(const Listing::Heading& heading, std::string title, std::string subtitle, unsigned width, unsigned length)
        : subtitle(std::move(subtitle)), width(width), length(length), heading_(heading), title_(std::move(title)) {}

    std::string subtitle;
    unsigned width, length;
    std::string_view what = "Page";

    void begin_page() { is_open_ = false; }
    void begin_part() {
        is_open_ = false;
        page_ = 0;
        ++part_;
    }
    // Too long a line goes on in the next one, from `column` on.
    void put(std::string_view line, std::size_t column) {
        if (!is_open_ || (length != 0 && lines_ >= length)) open();
        put_wrapped(line, column);
    }
    std::string take() {
        if (page_ == 0) open();
        return std::move(out_);
    }

private:
    void open() {
        is_open_ = true;
        if (!out_.empty()) out_ += '\f';
        ++page_;
        lines_ = 0;
        std::string first = heading_.program;
        fill_to(first, 60);
        put_wrapped(first + heading_.when, 0);
        std::string second = title_;
        fill_to(second, std::max<std::size_t>(column_after(second) + 1, 61));
        put_wrapped(second + std::format("{} {} - {}", what, page_, part_), 0);
        put_wrapped(subtitle, 0);
        put_wrapped("", 0);
    }
    void put_wrapped(std::string_view line, std::size_t column) {
        if (width == 0) return end(line);
        std::string now;
        std::size_t at = 0;
        for (const char c : line) {
            const std::size_t next = c == '\t' ? (at / 8 + 1) * 8 : at + 1;
            if (next > width && at > column) {
                end(now);
                now.clear();
                fill_to(now, column);
                at = column;
            }
            now += c;
            at = c == '\t' ? (at / 8 + 1) * 8 : at + 1;
        }
        end(now);
    }
    void end(std::string_view line) {
        out_ += line;
        out_ += "\r\n";
        ++lines_;
    }

    const Listing::Heading& heading_;
    std::string title_, out_;
    unsigned page_ = 0, part_ = 1, lines_ = 0;
    bool is_open_ = false;
};

}  // namespace

std::string listed_number(std::int64_t value, bool is_wide) {
    const auto size = value < 0 ? static_cast<std::uint64_t>(-value) : static_cast<std::uint64_t>(value);
    return std::format("{}{:0{}X}", value < 0 ? "-" : "", size, is_wide || size > 0xFFFF ? 8 : 4);
}

std::string listed_name(std::string_view name, unsigned depth) {
    std::string out(std::size_t{2} * depth, ' ');
    out += name;
    out += ' ';
    if (out.size() % 2 == 0) out += ' ';
    while (out.size() < kSourceColumn) out += ". ";
    if (out.ends_with(' ')) out.pop_back();
    return out;
}

Listing::Listing(const ListingSettings& settings) : settings_(settings) { begin(); }

Listing::~Listing() = default;

Listing::Entry& Listing::entry() { return current_ != nullptr ? *current_ : *outside_; }

void Listing::names_data() { entry().is_named = true; }

void Listing::begin() {
    entries_.clear();
    outside_ = std::make_unique<Entry>();
    current_ = nullptr;
    silent_ = 0;
    is_on_ = are_names_listed_ = true;
    shows_skipped_ = settings_.shows_all || settings_.shows_skipped;
    shows_written_ = settings_.shows_all || settings_.shows_written;
    macros_ = settings_.shows_all || settings_.shows_macros ? Macros::All : Macros::Code;
    title_ = settings_.title;
    left_out_.clear();
}

Listing::Entry* Listing::open(std::string text, const Origin& origin) {
    Entry& e = entries_.emplace_back();
    Entry* const before = std::exchange(current_, &e);
    e.text.push_back(std::move(text));
    e.origin = origin;
    e.is_on = is_on_;
    e.shows_skipped = shows_skipped_;
    e.shows_written = shows_written_;
    e.macros = macros_;
    return before;
}

void Listing::go_on(std::string text) { entry().text.push_back(std::move(text)); }

void Listing::put_before(std::size_t count) {
    if (count >= entries_.size()) return;
    const auto from = std::next(entries_.begin(), static_cast<std::ptrdiff_t>(count));
    auto line = std::find_if(std::make_reverse_iterator(from), entries_.rend(), [&](const Entry& e) { return &e == current_; });
    line = std::find_if(line, entries_.rend(), [](const Entry& e) { return !e.origin.is_written; });
    if (line != entries_.rend()) entries_.splice(std::prev(line.base()), entries_, from, entries_.end());
}

void Listing::skipped() { entry().is_skipped = true; }

void Listing::message(std::size_t number) { entry().messages.push_back(number); }

void Listing::place(std::uint32_t at, bool is_wide) {
    if (silent_ == 0 && entry().place.empty()) entry().place = std::format("{:0{}X}", at, is_wide ? 8 : 4);
}

void Listing::place_of(Entry* line, std::uint32_t at, bool is_wide) {
    if (line != nullptr) line->place = std::format("{:0{}X}", at, is_wide ? 8 : 4);
}

void Listing::value(const std::string& text, bool is_worth_showing) {
    entry().value = " =" + text;
    entry().is_value_worth = is_worth_showing;
}

void Listing::number(std::uint32_t at, std::span<const std::uint8_t> bytes) {
    if (silent_ != 0) return;
    std::string text;
    for (std::size_t i = bytes.size(); i-- > 0;) text += std::format("{:02X}", bytes[i]);
    entry().items.push_back({.kind = Item::Kind::Number, .text = std::move(text), .at = at});
}

void Listing::bytes(std::uint32_t at, std::span<const std::uint8_t> bytes, bool is_instruction) {
    if (silent_ != 0) return;
    std::vector<Item>& items = entry().items;
    for (const std::uint8_t b : bytes) {
        Item one{.kind = Item::Kind::Byte, .text = std::format("{:02X}", b), .at = at++, .is_instruction = is_instruction};
        if (is_instruction && std::ranges::all_of(items, [](const Item& i) { return i.kind == Item::Kind::Prefix; })) {
            const char* const mark = b == 0x26 || b == 0x2E || b == 0x36 || b == 0x3E || b == 0x64 || b == 0x65 ? ":" : b == 0x66 ? "|" : b == 0x67 ? "&" : b == 0xF0 || b == 0xF2 || b == 0xF3 ? "/" : "";
            if (*mark != '\0') one.kind = Item::Kind::Prefix;
            one.text += mark;
        }
        items.push_back(std::move(one));
    }
}

void Listing::correct(std::uint32_t at, std::uint8_t byte) {
    if (std::vector<Item>& items = entry().items; silent_ == 0 && !items.empty() && items.back().at == at) items.back().text = std::format("{:02X}", byte);
}

void Listing::refer(std::uint32_t at, const std::string& text) {
    if (silent_ != 0) return;
    std::vector<Item>& items = entry().items;
    const auto found = std::find_if(items.rbegin(), items.rend(), [&](const Item& i) { return i.at == at && i.kind != Item::Kind::Open && i.kind != Item::Kind::Close; });
    if (found == items.rend()) return;
    found->text = text;
    found->is_marked = true;
}

void Listing::open_repetition(std::uint32_t times, bool is_wide) {
    if (silent_ == 0) entry().items.push_back({.kind = Item::Kind::Open, .text = std::format("{:0{}X} [", times, is_wide ? 8 : 4)});
}

void Listing::close_repetition() {
    if (silent_ == 0) entry().items.push_back({.kind = Item::Kind::Close, .text = "]"});
}

void Listing::directive(std::string_view name, std::string_view rest) {
    Entry& e = entry();
    if (name == "title") {
        if (title_.empty()) title_ = std::string(rest);
    } else if (name == "subtitle" || name == "subttl") {
        e.has_subtitle = true;
        e.subtitle = std::string(rest);
    } else if (name == "page") {
        if (rest == "+") {
            e.begins_part = true;
        } else if (rest.empty()) {
            e.begins_page = true;
        } else {
            const std::size_t comma = rest.find(',');
            e.has_size = true;
            e.length = static_cast<unsigned>(number_of(trimmed(rest.substr(0, comma)), 10).value_or(0));
            if (comma != std::string_view::npos) e.width = static_cast<unsigned>(number_of(trimmed(rest.substr(comma + 1)), 10).value_or(0));
        }
    } else if (name == ".list") {
        is_on_ = e.is_on = true;
    } else if (name == ".nolist" || name == ".xlist") {
        is_on_ = false;
    } else if (name == ".listall") {
        is_on_ = e.is_on = shows_skipped_ = shows_written_ = true;
        macros_ = Macros::All;
    } else if (name == ".listif" || name == ".lfcond") {
        shows_skipped_ = true;
    } else if (name == ".nolistif" || name == ".sfcond") {
        shows_skipped_ = false;
    } else if (name == ".tfcond") {
        shows_skipped_ = !shows_skipped_;
    } else if (name == ".listmacro" || name == ".xall") {
        macros_ = Macros::Code;
    } else if (name == ".listmacroall" || name == ".lall") {
        macros_ = Macros::All;
    } else if (name == ".nolistmacro" || name == ".sall") {
        macros_ = Macros::None;
    }
}

void Listing::defined(const std::string& key) {
    if (!are_names_listed_) left_out_.insert(key);
}

bool Listing::is_shown(const Entry& e) {
    if (!e.messages.empty()) return true;
    if (!e.is_on || (e.is_skipped && !e.shows_skipped) || (e.origin.is_written && !e.shows_written)) return false;
    if (e.origin.depth == 0 || e.macros == Macros::All) return true;
    return e.macros == Macros::Code && (!e.place.empty() || !e.items.empty() || e.is_value_worth);
}

// The place and what is written there: as many lines as it needs.
std::vector<std::string> Listing::left_side(const Entry& e) {
    std::vector<std::string> out;
    if (!e.value.empty()) return {(e.place.empty() ? "" : " " + e.place) + e.value};
    if (e.place.empty() && e.items.empty()) return {""};
    std::string line = " " + e.place;
    if (e.items.empty()) return {line};
    const std::size_t start = line.size() + 2;
    line += e.is_named && e.items[0].kind != Item::Kind::Open ? " " : "  ";
    bool is_empty = true;
    std::size_t depth = 0;
    const auto new_line = [&] {
        out.push_back(std::move(line));
        line.assign(start + depth, ' ');
        is_empty = true;
    };
    for (const Item& i : e.items) {
        if (i.kind == Item::Kind::Close) {
            if (depth > 0) --depth;
            new_line();
        } else if (i.kind == Item::Kind::Open) {
            if (!is_empty) new_line();
        } else {
            // (room for the mark of what the linker fills in is kept)
            const std::size_t room = i.is_marked || i.kind == Item::Kind::Prefix ? 0 : i.kind == Item::Kind::Byte && i.is_instruction ? 1 : 2;
            const std::size_t at = line.size() + (is_empty ? 0 : 1);
            if (is_empty ? out.empty() && e.is_named && i.text.size() >= 16 : at + i.text.size() + room > kLastColumn) new_line();
        }
        if (!is_empty) line += ' ';
        line += i.text;
        is_empty = false;
        if (i.kind == Item::Kind::Open) {
            ++depth;
            new_line();
        }
    }
    out.push_back(std::move(line));
    return out;
}

std::string Listing::written(const Heading& heading, const std::function<std::string(std::size_t)>& message, std::span<const std::string> names) const {
    Pages pages(heading, title_.empty() ? heading.source : title_, settings_.subtitle, settings_.width, settings_.length);
    for (const Entry& e : entries_) {
        if (e.has_size) {
            if (e.length != 0) pages.length = e.length;
            if (e.width != 0) pages.width = e.width;
        }
        if (e.begins_part) pages.begin_part();
        else if (e.begins_page) pages.begin_page();
        if (is_shown(e)) {
            const std::vector<std::string> left = left_side(e);
            for (std::size_t i = 0; i < std::max(left.size(), e.text.size()); ++i) {
                std::string line = i < left.size() ? left[i] : "";
                if (i < e.text.size()) {
                    const std::string_view text = e.text[i];
                    if (e.origin.is_written) {
                        fill_to(line, 27);
                        line += '*';
                        if (!text.ends_with(':')) fill_to(line, 36);
                    } else {
                        if (e.origin.depth != 0) {
                            fill_to(line, 29);
                            line += std::to_string(e.origin.depth);
                        }
                        if (e.origin.is_included) {
                            fill_to(line, 30);
                            line += 'C';
                        }
                        if (!text.empty()) fill_to(line, kSourceColumn);
                    }
                    line += text;
                }
                pages.put(line, kSourceColumn);
            }
        }
        for (const std::size_t number : e.messages) pages.put(message(number), 0);
        if (e.has_subtitle) pages.subtitle = e.subtitle;
    }
    for (const std::size_t number : outside_->messages) pages.put(message(number), 0);
    if (names.empty()) return pages.take();
    pages.what = "Symbols";
    pages.begin_page();
    for (const std::string& line : names) pages.put(line, 40);
    return pages.take();
}

}  // namespace cb::build::own_masm
