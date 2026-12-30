// The listing (/Fl): each line of the source with its place and the bytes made of it, in pages, and the names at the end. The assembler tells of a
// line when it comes to it and of the bytes as they are written; each pass begins the listing anew, and the last one's is written out.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cb::build::own_masm {

struct ListingSettings {
    bool is_made = false;                   // /Fl
    bool shows_all = false;                 // /Sa: all of the four below
    bool shows_macros = false, shows_written = false;       // (.LISTMACROALL; /Sg: the lines the assembler writes itself)
    bool shows_skipped = false;             // /Sx: what an IF leaves out
    bool has_names = true;                  // not with /Sn
    unsigned width = 0, length = 0;         // /Sl, /Sp; 0: as long as it comes
    std::string title, subtitle;            // /St, /Ss
};

class Listing {
public:
    // Where a line comes from.
    struct Origin {
        int depth = 0;                      // of macros and loops
        bool is_included = false, is_written = false;       // out of an included file; by the assembler itself (.IF, a procedure's first instructions)
    };

    struct Entry;                           // a line

    explicit Listing(const ListingSettings& settings);
    ~Listing();
    Listing(const Listing&) = delete;
    Listing& operator=(const Listing&) = delete;

    void begin();                           // a pass
    // A line is worked on, until `close` is given what `open` returned. What is told meanwhile belongs to it, or to the lines opened within it.
    Entry* open(std::string text, const Origin& origin);
    void close(Entry* before) { current_ = before; }
    void add(std::string text, const Origin& origin) { close(open(std::move(text), origin)); }
    void go_on(std::string text);           // the line goes on in the next one of the source
    // The lines behind the first `count` come to stand before the line of the source that is worked on.
    std::size_t count() const { return entries_.size(); }
    void put_before(std::size_t count);
    Entry* current() const { return current_; }

    void skipped();                         // an IF leaves the line out
    void message(std::size_t number);       // one of the assembler's is about this line
    void place(std::uint32_t at, bool is_wide);
    void place_of(Entry* line, std::uint32_t at, bool is_wide);
    void value(const std::string& text, bool is_worth_showing);     // of a name: a number or a text
    void names_data();

    // What is written at a place: a number, or bytes one by one.
    void number(std::uint32_t at, std::span<const std::uint8_t> bytes);
    void bytes(std::uint32_t at, std::span<const std::uint8_t> bytes, bool is_instruction);
    void correct(std::uint32_t at, std::uint8_t byte);
    void refer(std::uint32_t at, const std::string& text);      // the linker fills in what is at that place
    void open_repetition(std::uint32_t times, bool is_wide);
    void close_repetition();
    // Nothing is told of while there is one of these.
    class Silence {
    public:
        explicit Silence(Listing* of) : of_(of) { if (of_ != nullptr) ++of_->silent_; }
        ~Silence() { if (of_ != nullptr) --of_->silent_; }
        Silence(const Silence&) = delete;
        Silence& operator=(const Silence&) = delete;
    private:
        Listing* of_;
    };

    // TITLE, SUBTITLE, PAGE, .LIST and the others that are only about the listing.
    void directive(std::string_view name, std::string_view rest);
    // Names left out of the last part (.NOCREF): `key` is defined now, or was named.
    void defined(const std::string& key);
    void leave_out(const std::string& key) { left_out_.insert(key); }
    void lists_names(bool on) { are_names_listed_ = on; }
    bool is_left_out(const std::string& key) const { return left_out_.contains(key); }

    struct Heading {
        std::string program, when, source;
    };
    // `names`: the last part, line by line.
    std::string written(const Heading& heading, const std::function<std::string(std::size_t)>& message, std::span<const std::string> names) const;

private:
    enum class Macros : std::uint8_t { None, Code, All };
    struct Item {
        enum class Kind : std::uint8_t { Number, Byte, Prefix, Open, Close } kind;
        std::string text;
        std::uint32_t at = 0;
        bool is_marked = false;             // R or E stands behind it
        bool is_instruction = false;
    };
    Entry& entry();
    static bool is_shown(const Entry& e);
    static std::vector<std::string> left_side(const Entry& e);

    const ListingSettings settings_;
    std::list<Entry> entries_;
    std::unique_ptr<Entry> outside_;        // for what belongs to no line
    Entry* current_ = nullptr;
    int silent_ = 0;
    bool is_on_ = true, shows_skipped_ = false, shows_written_ = false, are_names_listed_ = true;
    Macros macros_ = Macros::Code;
    std::string title_;
    std::set<std::string> left_out_;
};

struct Listing::Entry {
    std::vector<std::string> text;
    Origin origin;
    std::string place, value;
    std::vector<Item> items;
    std::vector<std::size_t> messages;
    bool is_named = false, is_on = true, is_skipped = false, shows_skipped = false, shows_written = false, is_value_worth = false;
    Macros macros = Macros::Code;
    // What the pages do before it.
    bool has_subtitle = false, begins_page = false, begins_part = false, has_size = false;
    std::string subtitle;
    unsigned length = 0, width = 0;
};

// A number as a listing shows it: as wide as places are.
std::string listed_number(std::int64_t value, bool is_wide);
// The name with points up to where the next column begins.
std::string listed_name(std::string_view name, unsigned depth = 0);

}  // namespace cb::build::own_masm
